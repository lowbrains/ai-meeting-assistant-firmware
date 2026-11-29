"""Контракт обмена на стороне приёмника (scripts/contract.py) по тем же примерам байтов, что и прошивка.

Сообщения сервера кодируются ровно в байты примеров, сообщения устройства из примеров разбираются в поля,
подпись приветствия совпадает с HMAC, посчитанной отдельно через openssl.
"""

from __future__ import annotations

import importlib.util
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VECTORS = ROOT / "tests" / "contract" / "vectors.txt"


def load_contract():
    spec = importlib.util.spec_from_file_location("contract", ROOT / "scripts" / "contract.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules["contract"] = module
    spec.loader.exec_module(module)
    return module


def vector(name: str) -> bytes:
    for line in VECTORS.read_text(encoding="utf-8").splitlines():
        if line.startswith(name + " "):
            return bytes.fromhex(line[len(name) + 1:].strip())
    raise AssertionError(f"нет примера {name}")


c = load_contract()
REC = c.RecId(boot=0x1122334455667788, seq=7)


class ServerMessages(unittest.TestCase):
    def test_server_messages_encode_as_in_contract(self) -> None:
        self.assertEqual(c.challenge(bytes(range(32, 64))), vector("server challenge"))
        self.assertEqual(c.welcome(), vector("server welcome"))
        self.assertEqual(c.ack(REC, 99), vector("server ack"))
        self.assertEqual(c.answer_start(), vector("server answer_start"))
        self.assertEqual(c.answer_frame([0, 256, -2]), vector("server answer_frame"))
        self.assertEqual(c.answer_end(), vector("server answer_end"))
        self.assertEqual(c.protocol_ready(REC), vector("server protocol_ready"))
        self.assertEqual(c.error(7), vector("server error"))

    def test_answer_frame_longer_than_100_ms_is_refused(self) -> None:
        self.assertEqual(len(c.answer_frame([0] * 1600)), 2 + 3200)
        with self.assertRaises(ValueError):
            c.answer_frame([0] * 1601)


class DeviceMessages(unittest.TestCase):
    def test_device_messages_decode_into_their_fields(self) -> None:
        hello = c.decode_device(vector("device hello"))
        self.assertEqual((hello.type, hello.device_id, hello.proof), ("hello", "room-1", bytes(range(32))))

        started = c.decode_device(vector("device rec_started"))
        self.assertEqual((started.type, started.id, started.offline), ("rec_started", REC, True))

        audio = c.decode_device(vector("device audio"))
        self.assertEqual((audio.type, audio.id, audio.frame), ("audio", REC, 5))
        self.assertEqual(audio.samples, [1, -1, 32767, -32768])

        question = c.decode_device(vector("device question_started"))
        self.assertEqual((question.type, question.id, question.in_recording, question.frame),
                         ("question_started", REC, True, 42))
        ended = c.decode_device(vector("device question_ended"))
        self.assertEqual((ended.type, ended.id.seq, ended.in_recording), ("question_ended", 8, False))

        stopped = c.decode_device(vector("device rec_stopped"))
        self.assertEqual((stopped.type, stopped.id, stopped.reason, stopped.frame),
                         ("rec_stopped", REC, "button", 1000))

    def test_hello_with_garbage_after_device_id_is_refused(self) -> None:
        hello = bytearray(vector("device hello"))
        hello[2 + 10] = ord("x")  # после нулей поля снова знак
        with self.assertRaises(ValueError):
            c.decode_device(bytes(hello))

    def test_broken_and_unknown_device_messages_are_refused(self) -> None:
        good = vector("device rec_stopped")
        for broken in (b"", good[:1], bytes([2]) + good[1:], good[:1] + b"\x99" + good[2:], good[:-1],
                       good + b"\x00", good[:14] + b"\x03" + good[15:], vector("server welcome")):
            with self.subTest(broken=broken.hex()):
                with self.assertRaises(ValueError):
                    c.decode_device(broken)


class Proof(unittest.TestCase):
    def test_hello_proof_is_hmac_sha256_of_challenge_and_device_id(self) -> None:
        key = bytes(range(0x40, 0x60))
        self.assertEqual(c.proof(key, bytes(range(32, 64)), "room-1"), vector("hmac proof"))


if __name__ == "__main__":
    unittest.main()
