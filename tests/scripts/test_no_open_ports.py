"""Ни одного открытого порта на устройстве: в нашем коде нет слушающих сокетов и серверов,
а скрипт перебора портов (scripts/scan-ports.py) находит открытый порт и молчит о закрытых.
"""

from __future__ import annotations

import re
import socket
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# Вызовы, которые открывают порт на устройстве: сокет на приём, веб-сервер, mDNS, консоль по сети
LISTENING = re.compile(r"\b(listen|accept|bind|httpd_start|httpd_ssl_start|mdns_init|esp_console_new_repl_\w+|"
                       r"esp_https_server\w*|lwip_listen|lwip_bind)\s*\(")
SERVER_OPTIONS = re.compile(r"^CONFIG_(\w*HTTPD\w*|\w*MDNS\w*|ESP_HTTPS_SERVER\w*|LWIP_IPV4_NAPT)=y", re.MULTILINE)


class Firmware(unittest.TestCase):
    def test_our_code_opens_no_port(self) -> None:
        sources = [p for d in ("main", "components") for p in (ROOT / d).rglob("*.[ch]")]
        self.assertTrue(sources)
        for path in sources:
            with self.subTest(path=path.relative_to(ROOT)):
                self.assertIsNone(LISTENING.search(path.read_text(encoding="utf-8")))

    def test_build_settings_enable_no_server(self) -> None:
        self.assertIsNone(SERVER_OPTIONS.search((ROOT / "sdkconfig.defaults").read_text(encoding="utf-8")))


class ScanPorts(unittest.TestCase):
    def scan(self, port: int) -> subprocess.CompletedProcess[str]:
        return subprocess.run([sys.executable, str(ROOT / "scripts" / "scan-ports.py"), "127.0.0.1", "--ports",
                               f"{port}-{port + 2}"], capture_output=True, text=True, timeout=30)

    def test_open_port_is_found(self) -> None:
        with socket.socket() as server:
            server.bind(("127.0.0.1", 0))
            server.listen()
            port = server.getsockname()[1]
            result = self.scan(port)
        self.assertEqual(result.returncode, 1, result.stdout)
        self.assertIn(str(port), result.stdout)

    def test_closed_ports_pass(self) -> None:
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        result = self.scan(port)
        self.assertEqual(result.returncode, 0, result.stdout)


if __name__ == "__main__":
    unittest.main()
