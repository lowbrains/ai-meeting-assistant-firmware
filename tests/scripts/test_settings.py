"""Настройки устройства (scripts/settings.py): проверка полей, исходник для прошивки, отказ без настроек.

Созданный исходник компилируется обычным компилятором вместе с заголовком прошивки, и программа печатает
значения обратно: так видно, что в прошивку попадает ровно то, что в файле настроек.
"""

from __future__ import annotations

import importlib.util
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "settings.py"
HEADER_DIR = ROOT / "components" / "device_settings" / "include"

# Выдуманные значения: ключ и пароль собираются кодом, чтобы поиск секретов не принял их за настоящие.
KEY = bytes(range(16)).hex() * 2
FINGERPRINT = ":".join(["AB"] * 32)
PASSWORD = "pass-" + "word" * 3 + ' "q" \\ end'
VALID = {
    "WIFI_SSID": 'Room "7" \\ wifi',
    "WIFI_PASSWORD": PASSWORD,
    "SERVER_URI": "wss://192.168.1.20:8443/device",
    "SERVER_CERT_SHA256": FINGERPRINT,
    "DEVICE_ID": "room-7",
    "DEVICE_KEY": KEY,
}

PRINT_MAIN = r"""
#include <stdio.h>
#include "device_settings.h"
static void hex(const uint8_t *b, int n) { for (int i = 0; i < n; i++) printf("%02x", b[i]); printf("\n"); }
int main(void) {
    printf("%s\n%s\n%s\n%s\n", device_settings.wifi_ssid, device_settings.wifi_password,
           device_settings.server_uri, device_settings.device_id);
    hex(device_settings.server_cert_sha256, DEVICE_SETTINGS_SHA256_LEN);
    hex(device_settings.device_key, DEVICE_SETTINGS_KEY_LEN);
    printf("%u\n", (unsigned)device_settings.speaker_volume);
    return 0;
}
"""


def load_module():
    spec = importlib.util.spec_from_file_location("device_settings_script", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class SettingsCase(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.settings = self.folder / "device.env"
        self.out = self.folder / "out" / "device_settings.c"

    def write(self, values: dict[str, str], mode: int = 0o600) -> None:
        self.settings.write_text("# настройки\n\n" + "".join(f"{k}={v}\n" for k, v in values.items()))
        os.chmod(self.settings, mode)

    def run_script(self, *args: str, env: dict[str, str] | None = None) -> subprocess.CompletedProcess[str]:
        full_env = {k: v for k, v in os.environ.items() if k != "DEVICE_SETTINGS"}
        full_env["HOME"] = str(self.folder / "home")
        full_env.update(env or {})
        return subprocess.run([sys.executable, str(SCRIPT), *args], capture_output=True, text=True, env=full_env)

    def generate(self) -> subprocess.CompletedProcess[str]:
        return self.run_script("generate", "--out", str(self.out), env={"DEVICE_SETTINGS": str(self.settings)})

    def compiled_values(self) -> list[str]:
        cc = shutil.which("cc") or shutil.which("gcc")
        self.assertIsNotNone(cc, "нет компилятора C")
        main = self.folder / "main.c"
        main.write_text(PRINT_MAIN)
        program = self.folder / "print"
        subprocess.run([cc, "-std=c17", "-Wall", "-Werror", "-I", str(HEADER_DIR), str(main), str(self.out),
                        "-o", str(program)], check=True)
        return subprocess.run([str(program)], capture_output=True, text=True, check=True).stdout.splitlines()


class Generate(SettingsCase):
    def test_firmware_gets_exactly_the_values_from_settings(self) -> None:
        self.write(VALID)
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.compiled_values(), [
            VALID["WIFI_SSID"], PASSWORD, VALID["SERVER_URI"], "room-7", "ab" * 32, KEY, "60",
        ])

    def test_secrets_are_not_written_as_text_into_the_source(self) -> None:
        self.write(VALID)
        self.generate()
        source = self.out.read_text()
        self.assertNotIn("word" * 3, source)
        self.assertNotIn(KEY, source)

    def test_fingerprint_without_colons_and_in_any_case_is_accepted(self) -> None:
        self.write({**VALID, "SERVER_CERT_SHA256": "Ab" * 32})
        self.assertEqual(self.generate().returncode, 0)
        self.assertEqual(self.compiled_values()[4], "ab" * 32)

    def test_unchanged_settings_do_not_touch_the_source(self) -> None:
        self.write(VALID)
        self.generate()
        os.utime(self.out, (1_000_000, 1_000_000))
        self.generate()
        self.assertEqual(self.out.stat().st_mtime, 1_000_000, "пересборка без причины")

    def test_default_settings_folder_is_in_home_config(self) -> None:
        home = self.folder / "home" / ".config" / "ai-meeting-assistant"
        home.mkdir(parents=True)
        self.settings = home / "device.env"
        self.write(VALID)
        result = self.run_script("generate", "--out", str(self.out))
        self.assertEqual(result.returncode, 0, result.stderr)


class Refusals(SettingsCase):
    def assert_refused(self, result: subprocess.CompletedProcess[str], *mentions: str) -> None:
        self.assertNotEqual(result.returncode, 0)
        for text in mentions:
            self.assertIn(text, result.stderr)
        self.assertFalse(self.out.exists(), "исходник с плохими настройками создан")

    def test_build_stops_without_settings_and_says_how_to_create_them(self) -> None:
        self.assert_refused(self.generate(), str(self.settings), "scripts/settings.py init")

    def test_each_bad_field_is_named_without_its_value(self) -> None:
        bad = {
            "WIFI_SSID": "",
            "WIFI_PASSWORD": "short1",
            "SERVER_URI": "ws://192.168.1.20:8443/device",
            "SERVER_CERT_SHA256": "ab" * 31,
            "DEVICE_ID": "room 7",
            "DEVICE_KEY": "zz" * 32,
        }
        self.write(bad)
        result = self.generate()
        self.assert_refused(result, *bad)
        self.assertNotIn("short1", result.stderr + result.stdout)
        self.assertNotIn("zz" * 32, result.stderr + result.stdout)

    def test_bad_settings_remove_the_previous_source(self) -> None:
        self.write(VALID)
        self.generate()
        self.write({**VALID, "DEVICE_KEY": "short"})
        self.assert_refused(self.generate(), "DEVICE_KEY")

    def test_open_wifi_without_password_is_refused(self) -> None:
        self.write({**VALID, "WIFI_PASSWORD": ""})
        self.assert_refused(self.generate(), "WIFI_PASSWORD")

    def test_missing_and_unknown_fields_are_refused(self) -> None:
        values = dict(VALID)
        del values["DEVICE_KEY"]
        values["WIFI_PASS"] = "typo"
        self.write(values)
        self.assert_refused(self.generate(), "DEVICE_KEY", "WIFI_PASS")

    def test_settings_readable_by_others_are_refused(self) -> None:
        self.write(VALID, mode=0o644)
        self.assert_refused(self.generate(), "chmod 600")

    def test_check_reports_without_printing_secrets(self) -> None:
        self.write(VALID)
        result = self.run_script("check", env={"DEVICE_SETTINGS": str(self.settings)})
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("word" * 3, result.stdout + result.stderr)
        self.assertNotIn(KEY, result.stdout + result.stderr)


class Init(SettingsCase):
    def make_cert(self) -> tuple[Path, str]:
        """Сертификат делает приёмник; отпечаток считается отдельно, стандартным ssl."""
        folder = self.folder / "tls"
        subprocess.run([sys.executable, str(ROOT / "scripts" / "receiver.py"), "cert", "--dir", str(folder)],
                       check=True, capture_output=True)
        cert = folder / "cert.pem"
        import hashlib
        import ssl
        return cert, hashlib.sha256(ssl.PEM_cert_to_DER_cert(cert.read_text())).hexdigest()

    def answers(self, values: dict[str, str]):
        asked_secret: list[str] = []

        def ask(prompt: str) -> str:
            for name in ("WIFI_SSID", "SERVER_URI", "DEVICE_ID"):
                if name in prompt:
                    return values[name]
            raise AssertionError(f"неожиданный вопрос: {prompt}")

        def ask_secret(prompt: str) -> str:
            asked_secret.append(prompt)
            return values["WIFI_PASSWORD"]

        return ask, ask_secret, asked_secret

    def test_init_asks_password_hidden_generates_key_and_takes_fingerprint_from_cert(self) -> None:
        module = load_module()
        cert, fingerprint = self.make_cert()
        ask, ask_secret, asked_secret = self.answers(VALID)
        module.init(self.settings, cert=cert, force=False, ask=ask, ask_secret=ask_secret)

        self.assertEqual(len(asked_secret), 2, "пароль спрашивается скрыто и дважды")
        self.assertEqual(stat.S_IMODE(self.settings.stat().st_mode), 0o600)
        values = module.read_settings(self.settings)
        self.assertEqual(values["WIFI_PASSWORD"], PASSWORD)
        self.assertEqual(values["SERVER_CERT_SHA256"], fingerprint)
        self.assertRegex(values["DEVICE_KEY"], r"^[0-9a-f]{64}$")
        self.assertEqual(self.generate().returncode, 0)

    def test_init_does_not_overwrite_existing_settings(self) -> None:
        module = load_module()
        self.write(VALID)
        cert, _ = self.make_cert()
        ask, ask_secret, _ = self.answers(VALID)
        with self.assertRaises(SystemExit):
            module.init(self.settings, cert=cert, force=False, ask=ask, ask_secret=ask_secret)
        self.assertEqual(module.read_settings(self.settings)["DEVICE_KEY"], KEY)

    def test_two_different_passwords_stop_init(self) -> None:
        module = load_module()
        cert, _ = self.make_cert()
        typed = iter([PASSWORD, PASSWORD + "x"])
        ask, _, _ = self.answers(VALID)
        with self.assertRaises(SystemExit):
            module.init(self.settings, cert=cert, force=False, ask=ask, ask_secret=lambda _: next(typed))
        self.assertFalse(self.settings.exists())


class Volume(SettingsCase):
    def test_speaker_volume_from_settings_reaches_firmware(self) -> None:
        self.write({**VALID, "SPEAKER_VOLUME": "75"})
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.compiled_values()[-1], "75")

    def test_settings_without_volume_play_at_sixty(self) -> None:
        # Настройки, созданные до громкости, сборку не останавливают
        self.write(VALID)
        self.assertEqual(self.generate().returncode, 0)
        self.assertEqual(self.compiled_values()[-1], "60")

    def test_volume_outside_zero_to_hundred_is_refused(self) -> None:
        for value in ("101", "-1", "loud", "", "7.5"):
            with self.subTest(value=value):
                self.write({**VALID, "SPEAKER_VOLUME": value})
                result = self.generate()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("SPEAKER_VOLUME", result.stderr)


class Fake(SettingsCase):
    def test_fake_settings_for_ci_build_pass_generation(self) -> None:
        result = self.run_script("fake", "--out", str(self.settings))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.generate().returncode, 0)
        self.assertEqual(self.compiled_values()[0], "ci-test-wifi")


if __name__ == "__main__":
    unittest.main()
