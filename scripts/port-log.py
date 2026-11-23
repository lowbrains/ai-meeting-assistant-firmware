#!/usr/bin/env python3
"""Журнал с порта платы в файл: 115200 бод, заданное время.

Линии DTR и RTS не трогаются: на платах с автоматической прошивкой они перезапускают чип или переводят его
в режим прошивки, а журнал должен сниматься с работающей платы как есть. Пока журнал пишется, порт занят:
перед прошивкой платы запись нужно дождаться или остановить.

  scripts/port-log.py --seconds 30             журнал за 30 секунд в фоне, скрипт сразу возвращается
  scripts/port-log.py --seconds 30 --wait      то же, но скрипт ждёт конца записи
  scripts/port-log.py --port /dev/cu.usbserial-110 --out build/logs/boot.log --wait

Нужен pyserial: он есть в окружении ESP-IDF.
"""

from __future__ import annotations

import argparse
import glob
import os
import sys
import time
from datetime import datetime
from pathlib import Path

try:
    import serial
except ImportError:
    raise SystemExit(
        "Нет pyserial: запустите скрипт Python-ом окружения ESP-IDF, например "
        "~/.espressif/python_env/idf5.5_py3.13_env/bin/python scripts/port-log.py, "
        "или сначала включите окружение: . ~/esp/esp-adf/export.sh"
    )

REPO = Path(__file__).resolve().parents[1]
BAUD = 115200
# Сколько ждать данных за одно чтение: так конец заданного времени проверяется несколько раз в секунду.
READ_TIMEOUT = 0.2


def board_port() -> str:
    """Порт платы, если он один: мост USB на macOS или Linux."""
    ports = sorted(glob.glob("/dev/cu.usbserial-*") + glob.glob("/dev/ttyUSB*"))
    if len(ports) == 1:
        return ports[0]
    found = ", ".join(ports) if ports else "ни одного"
    raise SystemExit(f"Порт платы не выбран: найдено {found}. Укажите его: --port /dev/cu.usbserial-...")


def open_port(name: str) -> serial.Serial:
    port = serial.Serial()
    port.port = name
    port.baudrate = BAUD
    port.timeout = READ_TIMEOUT
    # Линии задаются до открытия: pyserial включает их в момент открытия, и плата успела бы перезапуститься.
    port.dtr = False
    port.rts = False
    # Порт занят одной записью: вторая запись или прошивка не помешают ей молча.
    port.exclusive = True
    try:
        port.open()
    except (serial.SerialException, OSError) as error:
        raise SystemExit(f"Порт {name} не открылся: {error}")
    return port


def capture(port: serial.Serial, log, seconds: float) -> int:
    """Пишет в файл всё, что пришло из порта за заданное время; возвращает число байт."""
    size = 0
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        data = port.read(4096)
        if data:
            log.write(data)
            log.flush()
            size += len(data)
    return size


def detach() -> int:
    """Уходит в фон: родителю возвращает номер процесса записи, самому процессу записи 0."""
    pid = os.fork()
    if pid:
        return pid
    # У процесса записи нет терминала и вывода: иначе вызвавший ждал бы, пока закроется его вывод.
    os.setsid()
    devnull = os.open(os.devnull, os.O_RDWR)
    for fd in (0, 1, 2):
        os.dup2(devnull, fd)
    os.close(devnull)
    return 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Журнал с порта платы в файл, 115200 бод, без управления DTR и RTS.")
    parser.add_argument("--port", help="порт платы; по умолчанию единственный /dev/cu.usbserial-* или /dev/ttyUSB*")
    parser.add_argument("--seconds", type=float, default=30, help="сколько секунд писать, по умолчанию 30")
    parser.add_argument("--out", type=Path, help="файл журнала, по умолчанию build/logs/port-<дата-время>.log")
    parser.add_argument("--wait", action="store_true", help="ждать конца записи")
    args = parser.parse_args(argv)

    name = args.port or board_port()
    out = args.out or REPO / "build" / "logs" / f"port-{datetime.now():%Y%m%d-%H%M%S}.log"
    # Порт и файл открываются до ухода в фон: ошибка видна сразу, а файл есть, когда скрипт вернулся.
    port = open_port(name)
    out.parent.mkdir(parents=True, exist_ok=True)
    log = open(out, "wb")
    if not args.wait:
        pid = detach()
        if pid:
            print(f"Журнал с {name} пишется в {out}: {args.seconds:g} с, процесс {pid}.", flush=True)
            # Порт и файл остаются процессу записи: родитель уходит, ничего не закрывая.
            os._exit(0)
    size = capture(port, log, args.seconds)
    log.close()
    port.close()
    print(f"Журнал с {name} записан в {out}: {size} байт за {args.seconds:g} с.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
