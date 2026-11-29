"""Проверочный приёмник (scripts/receiver.py): настоящий TLS и WebSocket на этом компьютере.

Приёмник запускается отдельным процессом с самоподписанным сертификатом и выдуманными настройками
устройства. Тест подключается как устройство: проходит вызов и подпись, шлёт звук и вопрос.
"""

from __future__ import annotations

import hashlib
import importlib.util
import os
import re
import subprocess
import sys
import tempfile
import time
import unittest
import wave
from pathlib import Path

from wsclient import Client, Closed

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT / "scripts"
RECEIVER = SCRIPTS / "receiver.py"


def load(name: str):
    spec = importlib.util.spec_from_file_location(name, SCRIPTS / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


c = load("contract")
settings = load("settings")
REC = c.RecId(boot=0xB0070001, seq=1)
QUESTION = c.RecId(boot=0xB0070001, seq=2)


class ReceiverCase(unittest.TestCase):
    answer: list[int] | None = None

    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.out = self.folder / "out"
        self.settings = self.folder / "device.env"
        subprocess.run([sys.executable, str(SCRIPTS / "settings.py"), "fake", "--out", str(self.settings)],
                       check=True)
        values = settings.read_settings(self.settings)
        self.device_id = values["DEVICE_ID"]
        self.key = bytes.fromhex(values["DEVICE_KEY"])

        cert = subprocess.run([sys.executable, str(RECEIVER), "cert", "--dir", str(self.folder / "tls")],
                              capture_output=True, text=True, check=True)
        self.printed_fingerprint = re.search(r"[0-9a-f]{64}", cert.stdout).group(0)

        args = [sys.executable, str(RECEIVER), "serve", "--host", "127.0.0.1", "--port", "0",
                "--tls", str(self.folder / "tls"), "--settings", str(self.settings), "--out", str(self.out)]
        if self.answer is not None:
            answer_wav = self.folder / "answer.wav"
            with wave.open(str(answer_wav), "wb") as file:
                file.setnchannels(1)
                file.setsampwidth(2)
                file.setframerate(16000)
                file.writeframes(b"".join(s.to_bytes(2, "little", signed=True) for s in self.answer))
            args += ["--answer", str(answer_wav)]
        self.receiver = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.addCleanup(self.stop)
        line = self.receiver.stdout.readline()
        match = re.search(r"listening on 127\.0\.0\.1:(\d+)", line)
        self.assertIsNotNone(match, f"приёмник не запустился: {line}")
        self.port = int(match.group(1))

    def stop(self) -> None:
        self.receiver.terminate()
        self.receiver.wait(timeout=5)
        self.receiver.stdout.close()

    def connect(self) -> Client:
        client = Client(self.port)
        self.addCleanup(client.close)
        return client

    def hello(self, client: Client, key: bytes | None = None, device_id: str | None = None) -> bytes:
        challenge = client.recv()
        self.assertEqual(challenge[:2], bytes([c.VERSION, c.CHALLENGE]))
        nonce = challenge[2:]
        device_id = device_id or self.device_id
        proof = c.proof(key or self.key, nonce, device_id)
        client.send(bytes([c.VERSION, c.HELLO]) + device_id.encode().ljust(c.DEVICE_ID_LEN, b"\0") + proof)
        return nonce

    def accepted(self) -> Client:
        client = self.connect()
        self.hello(client)
        self.assertEqual(client.recv(), c.welcome())
        return client

    def assert_rejected(self, client: Client) -> None:
        with self.assertRaises(Closed):
            while True:
                self.assertNotEqual(client.recv(), c.welcome(), "чужое устройство принято")


def encode_audio(rec, frame: int, samples: list[int]) -> bytes:
    import struct
    return bytes([c.VERSION, c.AUDIO]) + struct.pack("<QII", rec.boot, rec.seq, frame) + struct.pack(
        f"<{len(samples)}h", *samples)


def encode_mark(kind: int, rec, value: int, frame: int) -> bytes:
    import struct
    return bytes([c.VERSION, kind]) + struct.pack("<QIBI", rec.boot, rec.seq, value, frame)


class Access(ReceiverCase):
    def test_known_device_with_right_key_is_welcomed(self) -> None:
        self.accepted()

    def test_every_connection_gets_a_fresh_challenge(self) -> None:
        first, second = self.connect(), self.connect()
        self.assertNotEqual(first.recv(), second.recv())

    def test_wrong_key_is_rejected(self) -> None:
        client = self.connect()
        self.hello(client, key=bytes(32))
        self.assert_rejected(client)

    def test_unknown_device_is_rejected(self) -> None:
        client = self.connect()
        self.hello(client, device_id="stranger")
        self.assert_rejected(client)

    def test_anything_but_hello_first_is_rejected(self) -> None:
        client = self.connect()
        client.recv()
        client.send(encode_audio(REC, 1, [0]))
        self.assert_rejected(client)

    def test_printed_fingerprint_is_the_certificate_the_receiver_presents(self) -> None:
        client = self.connect()
        self.assertEqual(hashlib.sha256(client.peer_cert).hexdigest(), self.printed_fingerprint)

    def test_tls_key_file_is_private(self) -> None:
        self.assertEqual(os.stat(self.folder / "tls" / "key.pem").st_mode & 0o077, 0)


class Recording(ReceiverCase):
    def test_recording_is_written_to_wav_and_each_frame_is_acked(self) -> None:
        client = self.accepted()
        client.send(bytes([c.VERSION, c.REC_STARTED]) + REC.boot.to_bytes(8, "little")
                    + REC.seq.to_bytes(4, "little") + b"\x00")
        client.send(encode_audio(REC, 1, [1, 2, 3]))
        self.assertEqual(client.recv(), c.ack(REC, 1))
        client.send(encode_audio(REC, 2, [-4, 5]))
        self.assertEqual(client.recv(), c.ack(REC, 2))
        client.send(encode_mark(c.REC_STOPPED, REC, 1, 2))

        path = self.out / f"{REC.name()}.wav"
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            try:
                with wave.open(str(path), "rb") as file:
                    if file.getnframes() == 5:
                        break
            except (FileNotFoundError, EOFError, wave.Error):
                pass
            time.sleep(0.05)
        with wave.open(str(path), "rb") as file:
            self.assertEqual((file.getnchannels(), file.getsampwidth(), file.getframerate()), (1, 2, 16000))
            frames = file.readframes(file.getnframes())
        samples = [int.from_bytes(frames[i:i + 2], "little", signed=True) for i in range(0, len(frames), 2)]
        self.assertEqual(samples, [1, 2, 3, -4, 5])

    def start(self, client: Client, rec=REC) -> None:
        client.send(bytes([c.VERSION, c.REC_STARTED]) + rec.boot.to_bytes(8, "little")
                    + rec.seq.to_bytes(4, "little") + b"\x00")

    def wav_samples(self, expected_count: int, rec=REC) -> list[int]:
        path = self.out / f"{rec.name()}.wav"
        deadline = time.monotonic() + 5
        frames = b""
        while time.monotonic() < deadline:
            try:
                with wave.open(str(path), "rb") as file:
                    frames = file.readframes(file.getnframes())
                if len(frames) == 2 * expected_count:
                    break
            except (FileNotFoundError, EOFError, wave.Error):
                pass
            time.sleep(0.05)
        return [int.from_bytes(frames[i:i + 2], "little", signed=True) for i in range(0, len(frames), 2)]

    def test_recording_continues_across_reconnection(self) -> None:
        client = self.accepted()
        self.start(client)
        client.send(encode_audio(REC, 1, [1, 2]))
        self.assertEqual(client.recv(), c.ack(REC, 1))
        client.close()

        again = self.accepted()
        again.send(encode_audio(REC, 2, [3]))
        self.assertEqual(again.recv(), c.ack(REC, 2), "frame after reconnection is not acked")
        again.send(encode_mark(c.REC_STOPPED, REC, 2, 2))
        self.assertEqual(self.wav_samples(3), [1, 2, 3])
        self.assertFalse(list(self.out.glob("question-*.wav")), "recording audio taken for a question")

    def test_repeated_frame_is_acked_but_written_once(self) -> None:
        client = self.accepted()
        self.start(client)
        client.send(encode_audio(REC, 1, [1, 2]))
        client.recv()
        client.send(encode_audio(REC, 1, [1, 2]))
        self.assertEqual(client.recv(), c.ack(REC, 1))
        client.send(encode_mark(c.REC_STOPPED, REC, 1, 1))
        self.assertEqual(self.wav_samples(2), [1, 2])

    def test_repeated_start_does_not_erase_recording(self) -> None:
        client = self.accepted()
        self.start(client)
        client.send(encode_audio(REC, 1, [7]))
        client.recv()
        self.start(client)
        client.send(encode_audio(REC, 2, [8]))
        client.recv()
        client.send(encode_mark(c.REC_STOPPED, REC, 1, 2))
        self.assertEqual(self.wav_samples(2), [7, 8])

    def test_frames_resent_after_stop_are_acked_and_kept(self) -> None:
        client = self.accepted()
        self.start(client)
        client.send(encode_audio(REC, 1, [1]))
        client.recv()
        client.send(encode_mark(c.REC_STOPPED, REC, 2, 2))
        client.send(encode_audio(REC, 2, [2]))
        self.assertEqual(client.recv(), c.ack(REC, 2))
        self.assertEqual(self.wav_samples(2), [1, 2])

    def test_broken_message_is_dropped_and_receiver_keeps_working(self) -> None:
        client = self.accepted()
        client.send(b"\x01\x99garbage")
        client.send_frame(0x1, b"text")
        client.send(bytes([c.VERSION, c.REC_STARTED]) + REC.boot.to_bytes(8, "little")
                    + REC.seq.to_bytes(4, "little") + b"\x01")
        client.send(encode_audio(REC, 7, [0]))
        self.assertEqual(client.recv(), c.ack(REC, 7))


class Answer(ReceiverCase):
    answer = list(range(-1700, 1700))  # 3400 отсчётов: три кадра по 1600, 1600 и 200

    def test_prepared_answer_follows_the_end_of_question(self) -> None:
        client = self.accepted()
        client.send(encode_mark(c.QUESTION_STARTED, QUESTION, 0, 0))
        client.send(encode_audio(QUESTION, 1, [0] * 160))
        client.send(encode_mark(c.QUESTION_ENDED, QUESTION, 0, 0))

        self.assertEqual(client.recv(), c.answer_start())
        received: list[int] = []
        while True:
            message = client.recv()
            if message == c.answer_end():
                break
            self.assertEqual(message[:2], bytes([c.VERSION, c.ANSWER_FRAME]))
            self.assertLessEqual(len(message) - 2, 2 * c.ANSWER_FRAME_MAX_SAMPLES)
            body = message[2:]
            received += [int.from_bytes(body[i:i + 2], "little", signed=True) for i in range(0, len(body), 2)]
        self.assertEqual(received, self.answer)


if __name__ == "__main__":
    unittest.main()
