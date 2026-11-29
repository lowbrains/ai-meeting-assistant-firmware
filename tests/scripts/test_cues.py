"""Упаковщик реплик (scripts/cues.py): кодек IMA ADPCM и образ раздела реплик.

Ожидаемые отсчёты ADPCM посчитаны вручную по таблицам IMA, те же байты проверяет декодер на C
(tests/host/cues/test_adpcm.c): упаковщик и прошивка понимают сжатый звук одинаково.
"""

from __future__ import annotations

import importlib.util
import math
import sys
import tempfile
import unittest
import wave
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# Пять отсчётов из трёх байтов: младший полубайт раньше. 7, 7: рост и шаг индекса +8; F: минус с тем же
# шагом; 0: самый малый шаг и индекс −1; 3: плюс без старшего бита. Последний полубайт байта 0x03 пустой.
HAND_BYTES = bytes([0x77, 0x0F, 0x03])
HAND_SAMPLES = [11, 41, -22, -13, 44]


def load_cues():
    spec = importlib.util.spec_from_file_location("cues", ROOT / "scripts" / "cues.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules["cues"] = module
    spec.loader.exec_module(module)
    return module


c = load_cues()


class Adpcm(unittest.TestCase):
    def test_decode_matches_hand_worked_example(self) -> None:
        self.assertEqual(c.decode(HAND_BYTES, 5), HAND_SAMPLES)

    def test_long_rise_saturates_at_int16_max(self) -> None:
        # Каждый полубайт 7 прибавляет почти два шага: за 40 отсчётов рост упирается в предел и стоит на нём
        samples = c.decode(bytes([0x77] * 20), 40)
        self.assertEqual(samples[-1], 32767)
        self.assertEqual(max(samples), 32767)

    def test_encoded_speech_band_tone_survives_round_trip(self) -> None:
        tone = [round(12000 * math.sin(2 * math.pi * 440 * i / 16000)) for i in range(16000)]
        data = c.encode(tone)
        self.assertEqual(len(data), 8000)  # 4:1 к 16 битам
        back = c.decode(data, len(tone))
        noise = sum((a - b) ** 2 for a, b in zip(tone, back))
        signal = sum(a * a for a in tone)
        self.assertGreater(10 * math.log10(signal / noise), 20)

    def test_odd_sample_count_pads_last_byte(self) -> None:
        self.assertEqual(len(c.encode([100, 200, 300])), 2)
        self.assertEqual(len(c.decode(c.encode([100, 200, 300]), 3)), 3)


class Image(unittest.TestCase):
    def test_layout_is_what_firmware_reads(self) -> None:
        image = c.build({"ask_tone": [0, 0]})
        # Заголовок 20 байт: метка, версия 1, одна реплика, запас, 16000 Гц, размер образа, CRC32 остатка
        self.assertEqual(image[:12], b"CUES\x01\x01\x00\x00\x80\x3e\x00\x00")
        self.assertEqual(int.from_bytes(image[12:16], "little"), 57)
        self.assertEqual(int.from_bytes(image[16:20], "little"), zlib.crc32(image[20:]))
        # Запись 36 байт: имя 24 байта с нулями, смещение звука, байты звука, отсчёты
        self.assertEqual(image[20:44], b"ask_tone" + bytes(16))
        self.assertEqual(image[44:56], (56).to_bytes(4, "little") + (1).to_bytes(4, "little") + (2).to_bytes(4, "little"))
        self.assertEqual(image[56:], b"\x00")

    def test_name_longer_than_its_field_is_refused(self) -> None:
        with self.assertRaises(ValueError):
            c.build({"x" * 24: [0]})

    def test_parse_returns_what_was_built(self) -> None:
        cues = {"greeting": [1, 2, 3], "ask_tone": [0] * 10}
        parsed = c.parse(c.build(cues))
        self.assertEqual({name: c.decode(data, count) for name, (data, count) in parsed.items()},
                         {"greeting": c.decode(c.encode([1, 2, 3]), 3), "ask_tone": [0] * 10})

    def test_broken_images_are_refused(self) -> None:
        good = bytearray(c.build({"greeting": [5] * 8}))
        flipped = bytearray(good)
        flipped[-1] ^= 0xFF
        erased = b"\xff" * len(good)  # раздел, в который ещё ничего не прошили
        empty = c.build({"greeting": []})  # реплика без звука: прошивка такую отвергает
        for broken in (bytes(good[:10]), bytes(good[:-1]), bytes(flipped), erased, empty):
            with self.subTest(size=len(broken)), self.assertRaises(ValueError):
                c.parse(broken)


def write_wav(path: Path, samples: list[int], rate: int = 16000, channels: int = 1) -> None:
    with wave.open(str(path), "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(b"".join(s.to_bytes(2, "little", signed=True) for s in samples for _ in range(channels)))


class Pack(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.fill()

    def fill(self) -> None:
        for i, name in enumerate(c.NAMES):
            write_wav(self.dir / f"{name}.wav", [i * 100] * 1600)

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def test_pack_takes_every_cue_of_the_device(self) -> None:
        out = self.dir / "cues.bin"
        c.pack(self.dir, out)
        parsed = c.parse(out.read_bytes())
        self.assertEqual(sorted(parsed), sorted(c.NAMES))
        self.assertTrue(all(count == 1600 for _, count in parsed.values()))

    def test_wrong_input_stops_packing(self) -> None:
        cases = {
            "нет файла": lambda: (self.dir / "link_stop.wav").unlink(),
            "не 16 кГц": lambda: write_wav(self.dir / "link_stop.wav", [0] * 4800, rate=48000),
            "стерео": lambda: write_wav(self.dir / "link_stop.wav", [0] * 1600, channels=2),
            "пусто": lambda: write_wav(self.dir / "link_stop.wav", []),
            "длиннее 10 с": lambda: write_wav(self.dir / "link_stop.wav", [0] * 16000 * 11),
        }
        for case, spoil in cases.items():
            with self.subTest(case):
                self.fill()
                spoil()
                with self.assertRaises(SystemExit):
                    c.pack(self.dir, self.dir / "cues.bin")
                self.assertFalse((self.dir / "cues.bin").exists())


class CommittedImage(unittest.TestCase):
    def test_repository_image_holds_every_cue(self) -> None:
        parsed = c.parse((ROOT / "components" / "device_cues" / "cues.bin").read_bytes())
        self.assertEqual(sorted(parsed), sorted(c.NAMES))
        seconds = {name: count / c.RATE for name, (_, count) in parsed.items()}
        self.assertLess(seconds["ask_tone"], 0.5)  # сигнал короткий
        for name in c.NAMES:
            with self.subTest(name):
                self.assertTrue(0.05 <= seconds[name] <= 10)


if __name__ == "__main__":
    unittest.main()
