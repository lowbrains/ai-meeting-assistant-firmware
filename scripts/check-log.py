#!/usr/bin/env python3
"""Нет ли в журнале с порта платы пароля Wi-Fi, ключа устройства и звука.

Секреты берутся из настроек устройства (как у сборки: DEVICE_SETTINGS или ~/.config/...). Ключ ищется
в любом регистре и с разделителями между байтами; звук ищется как шестнадцатеричный дамп байтов, которым
ESP-IDF печатает буферы. Найденное называется номером строки, сам секрет не печатается.

  scripts/check-log.py build/logs/boot.log      код 0: чисто, 1: нашлось, 2: журнал не прочитать
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import settings  # noqa: E402

# Строка дампа ESP_LOG_BUFFER_HEX(DUMP): адрес или начало строки, затем 8 и больше байтов подряд
HEX_DUMP = re.compile(r"(?:^|\s)(?:[0-9a-f]{2}[ ]{1,2}){8,}", re.IGNORECASE)


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    path = Path(sys.argv[1])
    try:
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError as error:
        print(f"Журнал не прочитать: {path} ({error.strerror})", file=sys.stderr)
        return 2
    values = settings.load_valid(settings.settings_path())
    password = values["WIFI_PASSWORD"]
    key = values["DEVICE_KEY"].strip().lower()

    found = []
    for number, line in enumerate(lines, start=1):
        packed = re.sub(r"[^0-9a-f]", "", line.lower())
        if password in line:
            found.append(f"line {number}: WIFI_PASSWORD")
        if key in packed:
            found.append(f"line {number}: DEVICE_KEY")
        if HEX_DUMP.search(line):
            found.append(f"line {number}: hex dump of bytes, possibly audio")
    if found:
        print(f"{path}: secrets in the log\n  " + "\n  ".join(found))
        return 1
    print(f"{path}: no secrets in {len(lines)} lines (WIFI_PASSWORD, DEVICE_KEY, hex dumps)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
