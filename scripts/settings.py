#!/usr/bin/env python3
"""Настройки устройства вне репозитория: Wi-Fi, адрес и отпечаток сертификата сервера, идентификатор и ключ,
громкость динамика.

Файл настроек: ~/.config/ai-meeting-assistant/device.env (или путь из DEVICE_SETTINGS), права 600.
Сборка прошивки зовёт generate и получает исходник со значениями в папке сборки; без настроек или с
плохими настройками сборка останавливается. Значения секретов скрипт не печатает никогда.

  scripts/settings.py init --cert server-cert.pem   создать настройки: пароль Wi-Fi спрашивается скрыто,
                                                    ключ устройства создаётся случайным, отпечаток берётся
                                                    из сертификата сервера
  scripts/settings.py check                         проверить настройки, ничего не печатая из секретов
  scripts/settings.py generate --out файл.c         исходник для прошивки (так зовёт сборка)
  scripts/settings.py fake --out файл               выдуманные настройки для сборки в CI
"""

from __future__ import annotations

import argparse
import getpass
import hashlib
import os
import re
import secrets
import ssl
import stat
import sys
from pathlib import Path
from typing import Callable

DEFAULT = Path("~/.config/ai-meeting-assistant/device.env")
FIELDS = ("WIFI_SSID", "WIFI_PASSWORD", "SERVER_URI", "SERVER_CERT_SHA256", "DEVICE_ID", "DEVICE_KEY")
# Необязательные поля и значения без них: настройки, созданные раньше поля, сборку не останавливают
OPTIONAL = {"SPEAKER_VOLUME": "60"}
CREATE_HINT = "Создать настройки: scripts/settings.py init --cert <сертификат сервера>"

DEVICE_ID = re.compile(r"[A-Za-z0-9._-]{1,32}")
HEX64 = re.compile(r"[0-9a-f]{64}")
# Адрес сервера: только wss://, без пробелов и управляющих знаков
SERVER_URI = re.compile(r"wss://[A-Za-z0-9.\-\[\]:]+(:[0-9]{1,5})?(/[A-Za-z0-9._~/\-]*)?")


def settings_path() -> Path:
    return Path(os.environ.get("DEVICE_SETTINGS") or DEFAULT).expanduser()


def fail(message: str) -> None:
    print(message, file=sys.stderr)
    raise SystemExit(1)


def read_settings(path: Path) -> dict[str, str]:
    values: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        name, sep, value = line.partition("=")
        # Значение берётся как есть до конца строки: кавычки и пробелы внутри пароля законны
        values[name.strip()] = value if sep else ""
    return values


def normalize_fingerprint(value: str) -> str:
    return value.replace(":", "").strip().lower()


def normalize_key(value: str) -> str:
    return value.strip().lower()


def device_key(values: dict[str, str]) -> bytes:
    """Ключ устройства байтами из проверенных настроек."""
    return bytes.fromhex(normalize_key(values["DEVICE_KEY"]))


def field_errors(values: dict[str, str]) -> list[str]:
    """Что не так с настройками: имена полей и правило, без самих значений."""
    errors = [f"{name}: нет поля" for name in FIELDS if name not in values]
    errors += [f"{name}: неизвестное поле" for name in values if name not in FIELDS and name not in OPTIONAL]

    ssid = values.get("WIFI_SSID")
    if ssid is not None and not (1 <= len(ssid.encode("utf-8")) <= 32 and ssid.isprintable()):
        errors.append("WIFI_SSID: имя сети от 1 до 32 байт, без управляющих знаков")
    password = values.get("WIFI_PASSWORD")
    # Только сети с паролем WPA2 или WPA3: открытая сеть без пароля не принимается
    if password is not None and not (8 <= len(password) <= 63 and all(" " <= c <= "~" for c in password)):
        errors.append("WIFI_PASSWORD: пароль сети WPA2 или WPA3 от 8 до 63 латинских знаков")
    uri = values.get("SERVER_URI")
    if uri is not None and not (len(uri) <= 200 and SERVER_URI.fullmatch(uri)):
        errors.append("SERVER_URI: адрес вида wss://адрес:порт/путь, только шифрованный канал")
    fingerprint = values.get("SERVER_CERT_SHA256")
    if fingerprint is not None and not HEX64.fullmatch(normalize_fingerprint(fingerprint)):
        errors.append("SERVER_CERT_SHA256: SHA-256 сертификата сервера, 64 шестнадцатеричных знака")
    device_id = values.get("DEVICE_ID")
    if device_id is not None and not DEVICE_ID.fullmatch(device_id):
        errors.append("DEVICE_ID: от 1 до 32 знаков из латиницы, цифр, точки, дефиса и подчёркивания")
    key = values.get("DEVICE_KEY")
    if key is not None and not HEX64.fullmatch(normalize_key(key)):
        errors.append("DEVICE_KEY: ключ устройства, 64 шестнадцатеричных знака")
    volume = values.get("SPEAKER_VOLUME")
    if volume is not None and not (re.fullmatch(r"[0-9]{1,3}", volume) and int(volume) <= 100):
        errors.append("SPEAKER_VOLUME: громкость динамика, целое от 0 до 100")
    return errors


def load_valid(path: Path) -> dict[str, str]:
    if not path.is_file():
        fail(f"Нет настроек устройства: {path}\n{CREATE_HINT}")
    if stat.S_IMODE(path.stat().st_mode) & 0o077:
        fail(f"Настройки {path} доступны не только владельцу: chmod 600 {path}")
    values = read_settings(path)
    errors = field_errors(values)
    if errors:
        fail(f"Настройки устройства {path} не годятся:\n  " + "\n  ".join(errors))
    return {**OPTIONAL, **values}


def c_bytes(data: bytes) -> str:
    return ", ".join(f"0x{b:02x}" for b in data)


def c_string(name: str, value: str) -> str:
    # Строка байтами, а не литералом: никакое значение не меняет смысл исходника
    return f"static const char {name}[] = {{{c_bytes(value.encode('utf-8') + b'\0')}}};\n"


def render(values: dict[str, str]) -> str:
    fingerprint = bytes.fromhex(normalize_fingerprint(values["SERVER_CERT_SHA256"]))
    key = device_key(values)
    return (
        "// Создано scripts/settings.py из настроек устройства вне репозитория. Не править и не коммитить.\n"
        '#include "device_settings.h"\n\n'
        + c_string("wifi_ssid", values["WIFI_SSID"])
        + c_string("wifi_password", values["WIFI_PASSWORD"])
        + c_string("server_uri", values["SERVER_URI"])
        + c_string("device_id", values["DEVICE_ID"])
        + "\nconst device_settings_t device_settings = {\n"
        "    .wifi_ssid = wifi_ssid,\n"
        "    .wifi_password = wifi_password,\n"
        "    .server_uri = server_uri,\n"
        f"    .server_cert_sha256 = {{{c_bytes(fingerprint)}}},\n"
        "    .device_id = device_id,\n"
        f"    .device_key = {{{c_bytes(key)}}},\n"
        f"    .speaker_volume = {int(values['SPEAKER_VOLUME'])},\n"
        "};\n"
    )


def write_private(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as file:
        file.write(text)
    os.chmod(path, 0o600)


def generate(out: Path) -> None:
    try:
        values = load_valid(settings_path())
    except SystemExit:
        # Прежний исходник с прежними значениями не должен попасть в прошивку молча
        out.unlink(missing_ok=True)
        raise
    text = render(values)
    # Тот же исходник не переписывается: иначе каждая сборка пересобирала бы прошивку
    if out.is_file() and out.read_text(encoding="utf-8") == text:
        return
    write_private(out, text)


def cert_fingerprint(cert: Path) -> str:
    try:
        der = ssl.PEM_cert_to_DER_cert(cert.read_text(encoding="ascii"))
    except (OSError, ValueError, UnicodeDecodeError):
        fail(f"Не прочитать сертификат сервера {cert}: нужен файл PEM")
    return hashlib.sha256(der).hexdigest()


def settings_text(values: dict[str, str]) -> str:
    return (
        "# Настройки устройства. Секреты: не коммитить, не пересылать, права 600.\n"
        + "".join(f"{name}={values[name]}\n" for name in FIELDS)
        + "".join(f"{name}={values.get(name, default)}\n" for name, default in OPTIONAL.items())
    )


def init(
    path: Path,
    cert: Path,
    force: bool,
    ask: Callable[[str], str] = input,
    ask_secret: Callable[[str], str] = getpass.getpass,
) -> None:
    if path.exists() and not force:
        fail(f"Настройки уже есть: {path}. Заменить с новым ключом устройства: init --force")
    values = {
        "WIFI_SSID": ask("Имя сети Wi-Fi (WIFI_SSID): ").strip(),
        "WIFI_PASSWORD": ask_secret("Пароль Wi-Fi (ввод не виден): "),
    }
    if ask_secret("Пароль Wi-Fi ещё раз: ") != values["WIFI_PASSWORD"]:
        fail("Пароли не совпали, настройки не записаны")
    values["SERVER_URI"] = ask("Адрес сервера (SERVER_URI, wss://адрес:порт/путь): ").strip()
    values["SERVER_CERT_SHA256"] = cert_fingerprint(cert)
    values["DEVICE_ID"] = ask("Идентификатор устройства (DEVICE_ID, например room-1): ").strip()
    values["DEVICE_KEY"] = secrets.token_hex(32)
    errors = field_errors(values)
    if errors:
        fail("Настройки не записаны:\n  " + "\n  ".join(errors))
    write_private(path, settings_text(values))
    print(f"Настройки записаны: {path}. Ключ устройства создан, его знает только этот файл.")


def fake(out: Path) -> None:
    values = {
        "WIFI_SSID": "ci-test-wifi",
        "WIFI_PASSWORD": secrets.token_hex(12),
        "SERVER_URI": "wss://127.0.0.1:8443/device",
        "SERVER_CERT_SHA256": secrets.token_hex(32),
        "DEVICE_ID": "ci-test",
        "DEVICE_KEY": secrets.token_hex(32),
    }
    write_private(out, settings_text(values))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    init_cmd = commands.add_parser("init", help="создать настройки")
    init_cmd.add_argument("--cert", type=Path, required=True, help="сертификат сервера PEM")
    init_cmd.add_argument("--force", action="store_true", help="заменить настройки и ключ устройства")
    commands.add_parser("check", help="проверить настройки")
    gen_cmd = commands.add_parser("generate", help="исходник для прошивки")
    gen_cmd.add_argument("--out", type=Path, required=True)
    fake_cmd = commands.add_parser("fake", help="выдуманные настройки для CI")
    fake_cmd.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()

    if args.command == "init":
        init(settings_path(), args.cert, args.force)
    elif args.command == "check":
        path = settings_path()
        values = load_valid(path)
        print(f"Настройки в порядке: {path}, устройство {values['DEVICE_ID']}, сервер {values['SERVER_URI']}")
    elif args.command == "generate":
        generate(args.out)
    elif args.command == "fake":
        fake(args.out)


if __name__ == "__main__":
    main()
