"""Контракт обмена устройства с сервером на стороне сервера: для проверочного приёмника и тестов.

Двоичные сообщения WebSocket, числа little-endian. Первый байт версия контракта, второй тип сообщения,
дальше поля фиксированной длины. Тот же контракт на C: components/server_link/include/server_contract.h.
Подпись приветствия: HMAC-SHA256 ключом устройства от вызова сервера и идентификатора устройства.
"""

from __future__ import annotations

import hashlib
import hmac
import re
import struct
from dataclasses import dataclass, field

VERSION = 1
ANSWER_FRAME_MAX_SAMPLES = 1600  # кадр ответа не длиннее 100 мс при 16 кГц
AUDIO_MAX_SAMPLES = 1600
NONCE_LEN = 32
DEVICE_ID_LEN = 32
PROOF_LEN = 32
DEVICE_ID = re.compile(rb"[A-Za-z0-9._-]{1,32}")

HELLO, REC_STARTED, AUDIO, QUESTION_STARTED, QUESTION_ENDED, REC_STOPPED = range(0x01, 0x07)
CHALLENGE, WELCOME, ACK, ANSWER_START, ANSWER_FRAME, ANSWER_END, PROTOCOL_READY, ERROR = range(0x81, 0x89)
STOP_REASONS = {1: "button", 2: "link_lost"}


@dataclass(frozen=True)
class RecId:
    """Идентификатор записи или отдельного потока вопроса: случайное число включения и номер."""

    boot: int
    seq: int

    def name(self) -> str:
        return f"{self.boot:016x}-{self.seq}"


@dataclass
class DeviceMessage:
    type: str
    device_id: str = ""
    proof: bytes = b""
    id: RecId | None = None
    offline: bool = False
    frame: int = 0
    samples: list[int] = field(default_factory=list)
    in_recording: bool = False
    reason: str = ""


def _header(kind: int) -> bytes:
    return bytes([VERSION, kind])


def _id(rec: RecId) -> bytes:
    return struct.pack("<QI", rec.boot, rec.seq)


def challenge(nonce: bytes) -> bytes:
    if len(nonce) != NONCE_LEN:
        raise ValueError("вызов это 32 байта")
    return _header(CHALLENGE) + nonce


def welcome() -> bytes:
    return _header(WELCOME)


def ack(rec: RecId, frame: int) -> bytes:
    return _header(ACK) + _id(rec) + struct.pack("<I", frame)


def answer_start() -> bytes:
    return _header(ANSWER_START)


def answer_frame(samples: list[int]) -> bytes:
    if not 1 <= len(samples) <= ANSWER_FRAME_MAX_SAMPLES:
        raise ValueError("кадр ответа от 1 до 1600 отсчётов")
    return _header(ANSWER_FRAME) + struct.pack(f"<{len(samples)}h", *samples)


def answer_end() -> bytes:
    return _header(ANSWER_END)


def protocol_ready(rec: RecId) -> bytes:
    return _header(PROTOCOL_READY) + _id(rec)


def error(code: int) -> bytes:
    return _header(ERROR) + struct.pack("<I", code)


def proof(key: bytes, nonce: bytes, device_id: str) -> bytes:
    return hmac.new(key, nonce + device_id.encode("ascii"), hashlib.sha256).digest()


def _flag(value: int) -> bool:
    if value not in (0, 1):
        raise ValueError("признак это 0 или 1")
    return value == 1


def decode_device(data: bytes) -> DeviceMessage:
    """Разбор сообщения устройства; ValueError, если оно битое, чужой версии или непонятное."""
    if len(data) < 2 or data[0] != VERSION:
        raise ValueError("не сообщение контракта этой версии")
    kind, body = data[1], data[2:]
    if kind == HELLO:
        # Идентификатор в поле 32 байта, остаток поля нули; после первого нуля только нули
        field = body[:DEVICE_ID_LEN]
        device_id = field.rstrip(b"\0")
        if len(body) != DEVICE_ID_LEN + PROOF_LEN or b"\0" in device_id or not DEVICE_ID.fullmatch(device_id):
            raise ValueError("приветствие не по контракту")
        return DeviceMessage("hello", device_id=device_id.decode("ascii"), proof=body[DEVICE_ID_LEN:])
    if kind == REC_STARTED:
        if len(body) != 13:
            raise ValueError("«запись начата» не по контракту")
        return DeviceMessage("rec_started", id=RecId(*struct.unpack("<QI", body[:12])), offline=_flag(body[12]))
    if kind == AUDIO:
        count, odd = divmod(len(body) - 16, 2)
        if len(body) < 18 or odd or count > AUDIO_MAX_SAMPLES:
            raise ValueError("кадр звука не по контракту")
        boot, seq, frame = struct.unpack("<QII", body[:16])
        return DeviceMessage("audio", id=RecId(boot, seq), frame=frame,
                             samples=list(struct.unpack(f"<{count}h", body[16:])))
    if kind in (QUESTION_STARTED, QUESTION_ENDED, REC_STOPPED):
        if len(body) != 17:
            raise ValueError("отметка не по контракту")
        boot, seq, value, frame = struct.unpack("<QIBI", body)
        rec = RecId(boot, seq)
        if kind == REC_STOPPED:
            if value not in STOP_REASONS:
                raise ValueError("неизвестная причина остановки")
            return DeviceMessage("rec_stopped", id=rec, reason=STOP_REASONS[value], frame=frame)
        name = "question_started" if kind == QUESTION_STARTED else "question_ended"
        return DeviceMessage(name, id=rec, in_recording=_flag(value), frame=frame)
    raise ValueError("неизвестный тип сообщения")
