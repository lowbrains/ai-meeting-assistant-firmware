#!/usr/bin/env python3
"""Реплики устройства: упаковка WAV в образ раздела реплик флеш-памяти и обратно.

Звук сжимается IMA ADPCM 4:1 (16 кГц, один канал, младший полубайт раньше), прошивка разжимает его тем же
способом (components/audio_adpcm). Образ лежит в components/device_cues/cues.bin, сборка прошивает его в
раздел cues.

  scripts/cues.py pack <папка WAV>        образ из <имя>.wav на каждую реплику (16 кГц, моно, 16 бит)
  scripts/cues.py check [образ]           проверить образ
  scripts/cues.py unpack <образ> --out <папка>   разжать в WAV, чтобы послушать
"""

from __future__ import annotations

import argparse
import struct
import sys
import wave
import zlib
from pathlib import Path

IMAGE = Path(__file__).resolve().parents[1] / "components" / "device_cues" / "cues.bin"

STEPS = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
    4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
    22385, 24623, 27086, 29794, 32767,
)
INDEX_SHIFT = (-1, -1, -1, -1, 2, 4, 6, 8)


class Adpcm:
    """Состояние кодека: предсказанный отсчёт и номер шага. Начало каждой реплики: 0 и 0."""

    def __init__(self) -> None:
        self.predictor = 0
        self.index = 0

    def step(self, nibble: int) -> int:
        """Разжать один полубайт: новый отсчёт."""
        step = STEPS[self.index]
        diff = step >> 3
        if nibble & 4:
            diff += step
        if nibble & 2:
            diff += step >> 1
        if nibble & 1:
            diff += step >> 2
        self.predictor += -diff if nibble & 8 else diff
        self.predictor = max(-32768, min(32767, self.predictor))
        self.index = max(0, min(len(STEPS) - 1, self.index + INDEX_SHIFT[nibble & 7]))
        return self.predictor


def encode(samples: list[int]) -> bytes:
    """Сжать отсчёты: полубайт на отсчёт, нечётный хвост добивается нулевым полубайтом."""
    state, nibbles = Adpcm(), []
    for sample in samples:
        diff = sample - state.predictor
        nibble = 8 if diff < 0 else 0
        diff = abs(diff)
        step = STEPS[state.index]
        for bit in (4, 2, 1):
            if diff >= step:
                nibble |= bit
                diff -= step
            step >>= 1
        # Кодер идёт тем же путём, что декодер: ошибка не копится
        state.step(nibble)
        nibbles.append(nibble)
    if len(nibbles) % 2:
        nibbles.append(0)
    return bytes(nibbles[i] | nibbles[i + 1] << 4 for i in range(0, len(nibbles), 2))


def decode(data: bytes, count: int) -> list[int]:
    """count отсчётов из сжатых байтов."""
    state, out = Adpcm(), []
    for byte in data:
        for nibble in (byte & 0x0F, byte >> 4):
            if len(out) < count:
                out.append(state.step(nibble))
    return out


# Образ раздела, числа little-endian. Заголовок: метка, версия, число реплик, запас, частота, размер образа,
# CRC32 всего после заголовка. Дальше запись на реплику: имя, смещение звука от начала образа, байты, отсчёты.
MAGIC = b"CUES"
VERSION = 1
RATE = 16000
HEADER = struct.Struct("<4sBBHIII")
ENTRY = struct.Struct("<24sIII")
NAME_MAX = 23  # имя с нулём в конце: прошивка сравнивает его как строку


def build(cues: dict[str, list[int]]) -> bytes:
    """Образ раздела из отсчётов 16 кГц по именам реплик."""
    entries, data = b"", b""
    start = HEADER.size + ENTRY.size * len(cues)
    for name, samples in cues.items():
        if not 0 < len(name.encode("ascii")) <= NAME_MAX:
            raise ValueError(f"имя реплики {name!r} длиннее {NAME_MAX} знаков")
        sound = encode(samples)
        entries += ENTRY.pack(name.encode("ascii"), start + len(data), len(sound), len(samples))
        data += sound
    body = entries + data
    return HEADER.pack(MAGIC, VERSION, len(cues), 0, RATE, HEADER.size + len(body), zlib.crc32(body)) + body


def parse(image: bytes) -> dict[str, tuple[bytes, int]]:
    """Сжатый звук и число отсчётов по именам; битый образ даёт ValueError."""
    if len(image) < HEADER.size:
        raise ValueError("образ короче заголовка")
    magic, version, count, _, rate, size, crc = HEADER.unpack_from(image)
    if magic != MAGIC or version != VERSION or rate != RATE:
        raise ValueError("не образ реплик этой версии")
    if not HEADER.size + ENTRY.size * count <= size <= len(image):
        raise ValueError("размер образа не сходится")
    if zlib.crc32(image[HEADER.size:size]) != crc:
        raise ValueError("контрольная сумма не сходится")
    cues = {}
    for i in range(count):
        raw, offset, length, samples = ENTRY.unpack_from(image, HEADER.size + ENTRY.size * i)
        name = raw.rstrip(b"\0").decode("ascii", errors="replace")
        if (offset < HEADER.size + ENTRY.size * count or offset + length > size or samples == 0
                or length != (samples + 1) // 2):
            raise ValueError(f"реплика {name}: звук вне образа")
        cues[name] = (image[offset:offset + length], samples)
    return cues


# Реплики устройства, имена как у звуков ядра (components/device_core): прошивка ищет реплику по имени
NAMES = (
    "greeting", "rec_start", "rec_stop_protocol", "rec_stop_short",
    "link_lost", "link_stop", "answer_failed", "ask_tone",
)
MAX_SECONDS = 10
PARTITION_SIZE = 0x100000  # раздел cues в partitions.csv


def fail(message: str) -> None:
    print(message, file=sys.stderr)
    raise SystemExit(1)


def read_wav(path: Path) -> list[int]:
    """Отсчёты WAV 16 кГц, 16 бит, один канал; другое останавливает упаковку."""
    try:
        with wave.open(str(path), "rb") as w:
            if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (RATE, 1, 2):
                fail(f"{path.name}: нужен WAV {RATE} Гц, один канал, 16 бит")
            frames = w.readframes(w.getnframes())
    except (OSError, wave.Error, EOFError) as error:
        fail(f"{path.name}: не прочитать WAV ({error})")
    samples = list(struct.unpack(f"<{len(frames) // 2}h", frames))
    if not 0 < len(samples) <= MAX_SECONDS * RATE:
        fail(f"{path.name}: реплика пустая или длиннее {MAX_SECONDS} с")
    return samples


def pack(wav_dir: Path, out: Path) -> None:
    """Образ раздела из <имя>.wav на каждую реплику устройства."""
    image = build({name: read_wav(wav_dir / f"{name}.wav") for name in NAMES})
    if len(image) > PARTITION_SIZE:
        fail(f"образ {len(image)} байт не помещается в раздел {PARTITION_SIZE} байт")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(image)


def check(path: Path) -> dict[str, tuple[bytes, int]]:
    try:
        cues = parse(path.read_bytes())
    except (OSError, ValueError) as error:
        fail(f"{path}: {error}")
    missing = sorted(set(NAMES) - set(cues))
    if missing:
        fail(f"{path}: нет реплик {', '.join(missing)}")
    return cues


def unpack(cues: dict[str, tuple[bytes, int]], out_dir: Path) -> None:
    """Разжать проверенный образ обратно в WAV: послушать то, что сыграет устройство."""
    out_dir.mkdir(parents=True, exist_ok=True)
    for name, (data, count) in cues.items():
        with wave.open(str(out_dir / f"{name}.wav"), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(struct.pack(f"<{count}h", *decode(data, count)))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    pack_cmd = commands.add_parser("pack", help="образ раздела из папки WAV")
    pack_cmd.add_argument("wav_dir", type=Path)
    pack_cmd.add_argument("--out", type=Path, default=IMAGE)
    check_cmd = commands.add_parser("check", help="проверить образ")
    check_cmd.add_argument("image", type=Path, nargs="?", default=IMAGE)
    unpack_cmd = commands.add_parser("unpack", help="образ обратно в WAV")
    unpack_cmd.add_argument("image", type=Path)
    unpack_cmd.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()

    if args.command == "pack":
        pack(args.wav_dir, args.out)
    cues = check(args.out if args.command == "pack" else args.image)
    if args.command == "unpack":
        unpack(cues, args.out)
    total = sum(count for _, count in cues.values()) / RATE
    print(f"Образ в порядке: {len(cues)} реплик, {total:.1f} с звука")


if __name__ == "__main__":
    main()
