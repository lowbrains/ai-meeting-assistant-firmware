#!/usr/bin/env python3
"""Проверочный приёмник по контракту обмена: инструмент проверки прошивки на плате, а не сервер продукта.

TLS с самоподписанным сертификатом, WebSocket, вызов и подпись ключом устройства. Пускает только
устройство из настроек (DEVICE_ID и DEVICE_KEY), пишет звук записей и вопросов в WAV, подтверждает
каждый кадр записи, на конец вопроса может ответить заготовленным звуком. Нужен Python окружения ESP-IDF:
стандартная библиотека и cryptography (для сертификата).

  scripts/receiver.py cert --dir build/receiver/tls     сертификат и ключ TLS, печатает отпечаток SHA-256
  scripts/receiver.py serve --tls build/receiver/tls    приём на 0.0.0.0:8443, путь /device
        [--port 8443] [--settings device.env] [--out build/receiver] [--answer ответ.wav]
"""

from __future__ import annotations

import argparse
import asyncio
import base64
import datetime
import hashlib
import hmac
import os
import secrets
import ssl
import struct
import sys
import wave
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import contract  # noqa: E402
import settings  # noqa: E402

WS_GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
REQUEST_MAX = 8192
MESSAGE_MAX = 64 * 1024  # больше устройство по контракту не шлёт
HELLO_TIMEOUT_S = 10
ANSWER_MAX_SAMPLES = 60 * 16000


def log(text: str) -> None:
    print(text, flush=True)


def make_cert(folder: Path) -> str:
    """Самоподписанный сертификат ECDSA P-256 и закрытый ключ с правами 600; возвращает отпечаток."""
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.x509.oid import NameOID

    folder.mkdir(parents=True, exist_ok=True)
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "test-receiver")])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key())
            .serial_number(x509.random_serial_number()).not_valid_before(now)
            .not_valid_after(now + datetime.timedelta(days=825)).sign(key, hashes.SHA256()))
    key_pem = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                serialization.NoEncryption())
    settings.write_private(folder / "key.pem", key_pem.decode("ascii"))
    (folder / "cert.pem").write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    return settings.cert_fingerprint(folder / "cert.pem")


def load_answer(path: Path) -> list[int]:
    with wave.open(str(path), "rb") as file:
        if (file.getnchannels(), file.getsampwidth(), file.getframerate()) != (1, 2, 16000):
            raise SystemExit(f"Ответ {path}: нужен WAV 16 кГц, 16 бит, один канал")
        if file.getnframes() > ANSWER_MAX_SAMPLES:
            raise SystemExit(f"Ответ {path} длиннее 60 секунд")
        frames = file.readframes(file.getnframes())
    return list(struct.unpack(f"<{len(frames) // 2}h", frames))


class WebSocket:
    """Серверная сторона WebSocket: двоичные и текстовые сообщения, ping и закрытие."""

    def __init__(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        self.reader, self.writer = reader, writer

    async def handshake(self, path: str) -> bool:
        request = await self.reader.readuntil(b"\r\n\r\n")
        if len(request) > REQUEST_MAX:
            return False
        lines = request.decode("latin-1").split("\r\n")
        parts = lines[0].split(" ")
        headers = {k.strip().lower(): v.strip() for k, _, v in (line.partition(":") for line in lines[1:] if line)}
        key = headers.get("sec-websocket-key", "")
        if len(parts) != 3 or parts[0] != "GET" or parts[1] != path or "websocket" not in headers.get(
                "upgrade", "").lower() or not key:
            self.writer.write(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n")
            await self.writer.drain()
            return False
        accept = base64.b64encode(hashlib.sha1(key.encode() + WS_GUID).digest()).decode()
        self.writer.write(
            f"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
            f"Sec-WebSocket-Accept: {accept}\r\n\r\n".encode()
        )
        await self.writer.drain()
        return True

    async def _frame(self) -> tuple[bool, int, bytes]:
        first, second = await self.reader.readexactly(2)
        length = second & 0x7F
        if length == 126:
            length = struct.unpack(">H", await self.reader.readexactly(2))[0]
        elif length == 127:
            length = struct.unpack(">Q", await self.reader.readexactly(8))[0]
        if not second & 0x80 or length > MESSAGE_MAX:
            raise ConnectionError("кадр WebSocket без маски или слишком большой")
        mask = await self.reader.readexactly(4)
        data = await self.reader.readexactly(length)
        return bool(first & 0x80), first & 0x0F, bytes(b ^ mask[i % 4] for i, b in enumerate(data))

    async def receive(self) -> tuple[bool, bytes]:
        """Следующее сообщение: (двоичное ли, байты). Закрытие и обрыв поднимают ConnectionError."""
        message, binary = b"", True
        while True:
            fin, opcode, data = await self._frame()
            if opcode == 0x8:
                await self.send_frame(0x8, data[:2])
                raise ConnectionError("устройство закрыло соединение")
            if opcode == 0x9:
                await self.send_frame(0xA, data)
                continue
            if opcode == 0xA:
                continue
            if opcode in (0x1, 0x2):
                message, binary = data, opcode == 0x2
            elif opcode == 0x0:
                message += data
            if len(message) > MESSAGE_MAX:
                raise ConnectionError("сообщение слишком большое")
            if fin:
                return binary, message

    async def send_frame(self, opcode: int, payload: bytes) -> None:
        header = bytes([0x80 | opcode])
        if len(payload) < 126:
            header += bytes([len(payload)])
        elif len(payload) < 65536:
            header += bytes([126]) + struct.pack(">H", len(payload))
        else:
            header += bytes([127]) + struct.pack(">Q", len(payload))
        self.writer.write(header + payload)
        await self.writer.drain()

    async def send(self, payload: bytes) -> None:
        await self.send_frame(0x2, payload)

    async def close(self, code: int) -> None:
        try:
            await self.send_frame(0x8, struct.pack(">H", code))
        except ConnectionError:
            pass


@dataclass
class Stream:
    """Звук записи или отдельного вопроса. Живёт в приёмнике, а не в соединении: после обрыва запись
    продолжается, накопленное устройство досылает. Кадр узнаётся по паре «поток, номер»."""

    path: Path
    recording: bool
    samples: bytearray = field(default_factory=bytearray)
    frames: set[int] = field(default_factory=set)
    stopped: bool = False  # запись остановлена: досланные кадры сразу попадают в файл

    def save(self) -> None:
        """WAV целиком заново: так поздние кадры после остановки тоже попадают в файл."""
        self.path.parent.mkdir(parents=True, exist_ok=True)
        part = self.path.with_suffix(".part")
        with wave.open(str(part), "wb") as file:
            file.setnchannels(1)
            file.setsampwidth(2)
            file.setframerate(16000)
            file.writeframes(bytes(self.samples))
        part.replace(self.path)


class Receiver:
    def __init__(self, device_id: str, key: bytes, out: Path, path: str, answer: list[int] | None) -> None:
        self.device_id, self.key, self.out, self.path, self.answer = device_id, key, out, path, answer
        self.streams: dict[contract.RecId, Stream] = {}

    def stream(self, rec: contract.RecId, recording: bool) -> Stream:
        if rec not in self.streams:
            prefix = "" if recording else "question-"
            self.streams[rec] = Stream(self.out / f"{prefix}{rec.name()}.wav", recording)
        return self.streams[rec]

    def save_all(self) -> None:
        for stream in self.streams.values():
            stream.save()

    async def connection(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        peer = writer.get_extra_info("peername")
        ws = WebSocket(reader, writer)
        try:
            if not await asyncio.wait_for(ws.handshake(self.path), HELLO_TIMEOUT_S):
                return
            if not await self.authenticate(ws, peer):
                return
            while True:
                binary, data = await ws.receive()
                await self.handle(ws, binary, data)
        except (ConnectionError, asyncio.IncompleteReadError, asyncio.LimitOverrunError, asyncio.TimeoutError,
                ssl.SSLError) as error:
            log(f"{peer}: connection closed ({error.__class__.__name__})")
        finally:
            # Записанное до обрыва уже в файлах; запись продолжится в тех же потоках
            self.save_all()
            writer.close()

    async def authenticate(self, ws: WebSocket, peer) -> bool:
        nonce = secrets.token_bytes(contract.NONCE_LEN)
        await ws.send(contract.challenge(nonce))
        binary, data = await asyncio.wait_for(ws.receive(), HELLO_TIMEOUT_S)
        try:
            hello = contract.decode_device(data) if binary else None
        except ValueError:
            hello = None
        if hello is None or hello.type != "hello":
            log(f"{peer}: rejected, first message is not hello")
        elif hello.device_id != self.device_id:
            log(f"{peer}: rejected, unknown device")
        elif not hmac.compare_digest(hello.proof, contract.proof(self.key, nonce, hello.device_id)):
            log(f"{peer}: rejected, wrong key of device {hello.device_id}")
        else:
            await ws.send(contract.welcome())
            log(f"{peer}: device {hello.device_id} accepted")
            return True
        await ws.close(1008)
        return False

    async def handle(self, ws: WebSocket, binary: bool, data: bytes) -> None:
        if not binary:
            log(f"dropped text message of {len(data)} bytes")
            return
        try:
            msg = contract.decode_device(data)
        except ValueError as error:
            log(f"dropped message of {len(data)} bytes: {error}")
            return
        if msg.type == "rec_started":
            # Повторное «запись начата» после обрыва не начинает файл заново
            log(f"recording {msg.id.name()} started{' offline' if msg.offline else ''}")
            self.stream(msg.id, recording=True)
        elif msg.type == "audio":
            stream = self.stream(msg.id, recording=False)
            if msg.frame not in stream.frames:
                stream.frames.add(msg.frame)
                stream.samples += struct.pack(f"<{len(msg.samples)}h", *msg.samples)
                if stream.stopped:
                    stream.save()
            # Повторный кадр тоже подтверждается: устройство досылает то, что не дошло до подтверждения
            if stream.recording:
                await ws.send(contract.ack(msg.id, msg.frame))
        elif msg.type == "question_started":
            log(f"question {msg.id.name()} started, in recording: {msg.in_recording}, frame {msg.frame}")
        elif msg.type == "question_ended":
            log(f"question {msg.id.name()} ended, frame {msg.frame}")
            if not msg.in_recording and msg.id in self.streams:
                self.streams[msg.id].save()
            if self.answer is not None:
                await self.send_answer(ws)
        elif msg.type == "rec_stopped":
            stream = self.stream(msg.id, recording=True)
            stream.stopped = True
            stream.save()
            log(f"recording {msg.id.name()} stopped by {msg.reason}, last frame {msg.frame}, "
                f"{len(stream.samples) / 32000:.1f} s")
        elif msg.type == "hello":
            log("dropped repeated hello")

    async def send_answer(self, ws: WebSocket) -> None:
        await ws.send(contract.answer_start())
        step = contract.ANSWER_FRAME_MAX_SAMPLES
        for i in range(0, len(self.answer), step):
            await ws.send(contract.answer_frame(self.answer[i:i + step]))
        await ws.send(contract.answer_end())
        log(f"answer sent: {len(self.answer) / 16000:.1f} s")


async def serve(args: argparse.Namespace) -> None:
    values = settings.load_valid(args.settings.expanduser())
    receiver = Receiver(values["DEVICE_ID"], settings.device_key(values), args.out,
                        args.path, load_answer(args.answer) if args.answer else None)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(args.tls / "cert.pem", args.tls / "key.pem")
    server = await asyncio.start_server(receiver.connection, args.host, args.port, ssl=context)
    host, port = server.sockets[0].getsockname()[:2]
    log(f"listening on {host}:{port}{args.path}, certificate SHA-256 {settings.cert_fingerprint(args.tls / 'cert.pem')}")
    async with server:
        await server.serve_forever()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    cert_cmd = commands.add_parser("cert", help="сертификат и ключ TLS приёмника")
    cert_cmd.add_argument("--dir", type=Path, required=True)
    serve_cmd = commands.add_parser("serve", help="принимать устройство")
    serve_cmd.add_argument("--tls", type=Path, required=True, help="папка с cert.pem и key.pem")
    serve_cmd.add_argument("--host", default="0.0.0.0")
    serve_cmd.add_argument("--port", type=int, default=8443)
    serve_cmd.add_argument("--path", default="/device")
    serve_cmd.add_argument("--settings", type=Path, default=settings.settings_path())
    serve_cmd.add_argument("--out", type=Path, default=Path("build/receiver"))
    serve_cmd.add_argument("--answer", type=Path, help="заготовленный ответ: WAV 16 кГц, 16 бит, один канал")
    args = parser.parse_args()
    if args.command == "cert":
        print(f"Сертификат {args.dir / 'cert.pem'}, SHA-256 {make_cert(args.dir)}")
    else:
        try:
            asyncio.run(serve(args))
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
