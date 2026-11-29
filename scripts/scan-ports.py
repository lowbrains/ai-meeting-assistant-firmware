#!/usr/bin/env python3
"""Открытые порты TCP устройства в сети: перебор всех 65535 портов соединением.

У устройства не должно быть ни одного: оно само подключается к своему серверу и ничего не слушает.

  scripts/scan-ports.py 192.168.1.50            код 0: открытых нет, 1: есть открытые
  scripts/scan-ports.py 192.168.1.50 --ports 1-1024
"""

from __future__ import annotations

import argparse
import asyncio
import sys

PARALLEL = 256
TIMEOUT_S = 1.0


async def is_open(host: str, port: int, slots: asyncio.Semaphore) -> bool:
    async with slots:
        try:
            _, writer = await asyncio.wait_for(asyncio.open_connection(host, port), TIMEOUT_S)
        except (OSError, asyncio.TimeoutError):
            return False
        writer.close()
        return True


async def scan(host: str, first: int, last: int) -> list[int]:
    slots = asyncio.Semaphore(PARALLEL)
    ports = range(first, last + 1)
    results = await asyncio.gather(*(is_open(host, p, slots) for p in ports))
    return [p for p, ok in zip(ports, results) if ok]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("host")
    parser.add_argument("--ports", default="1-65535", help="диапазон, например 1-1024")
    args = parser.parse_args()
    first, _, last = args.ports.partition("-")
    first_port, last_port = int(first), int(last or first)
    if not 1 <= first_port <= last_port <= 65535:
        parser.error("диапазон портов от 1 до 65535")
    found = asyncio.run(scan(args.host, first_port, last_port))
    if found:
        print(f"{args.host}: open TCP ports {', '.join(map(str, found))}")
        return 1
    print(f"{args.host}: no open TCP ports in {first_port}-{last_port}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
