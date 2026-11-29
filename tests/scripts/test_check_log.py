"""Поиск секретов в журнале с порта платы (scripts/check-log.py): пароль Wi-Fi, ключ устройства и звук.

Сам секрет скрипт не печатает: только номер строки и что нашлось, чтобы отчёт можно было приложить.
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT / "scripts"


class CheckLog(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.settings = self.folder / "device.env"
        subprocess.run([sys.executable, str(SCRIPTS / "settings.py"), "fake", "--out", str(self.settings)],
                       check=True)
        values = dict(line.split("=", 1) for line in self.settings.read_text().splitlines() if "=" in line)
        self.password, self.key = values["WIFI_PASSWORD"], values["DEVICE_KEY"]
        self.log = self.folder / "boot.log"

    def check(self, text: str) -> subprocess.CompletedProcess[str]:
        self.log.write_text(text)
        env = {**os.environ, "DEVICE_SETTINGS": str(self.settings)}
        return subprocess.run([sys.executable, str(SCRIPTS / "check-log.py"), str(self.log)], capture_output=True,
                              text=True, env=env)

    def assert_found(self, text: str, what: str) -> None:
        result = self.check(text)
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn(what, result.stdout)
        self.assertIn("line 2", result.stdout)
        self.assertNotIn(self.password, result.stdout + result.stderr)
        self.assertNotIn(self.key, result.stdout.lower() + result.stderr.lower())

    def test_clean_log_passes(self) -> None:
        result = self.check("I (31) boot: ESP-IDF v5.5.3\nI (900) net: wifi connected\n")
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn("no secrets", result.stdout)

    def test_wifi_password_is_found(self) -> None:
        self.assert_found(f"I (1) x: ok\nI (2) wifi: pass {self.password}\n", "WIFI_PASSWORD")

    def test_device_key_is_found_in_any_case_and_with_separators(self) -> None:
        self.assert_found(f"ok\nkey {self.key.upper()}\n", "DEVICE_KEY")
        spaced = " ".join(self.key[i:i + 2] for i in range(0, len(self.key), 2))
        self.assert_found(f"ok\nkey {spaced}\n", "DEVICE_KEY")

    def test_hex_dump_of_bytes_is_found_as_possible_audio(self) -> None:
        dump = "I (5) main: 0x3ffb1234   00 01 02 03 04 05 06 07  08 09 0a 0b 0c 0d 0e 0f  |................|\n"
        self.assert_found("ok\n" + dump, "hex dump")

    def test_missing_log_is_an_error_not_a_pass(self) -> None:
        env = {**os.environ, "DEVICE_SETTINGS": str(self.settings)}
        result = subprocess.run([sys.executable, str(SCRIPTS / "check-log.py"), str(self.folder / "none.log")],
                                capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 2)


if __name__ == "__main__":
    unittest.main()
