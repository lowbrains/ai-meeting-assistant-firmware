"""Журнал с порта платы (scripts/port-log.py) без платы: порт заменяет псевдотерминал.

То, что тест пишет в ведущую сторону псевдотерминала, скрипт читает из ведомой, как с моста USB платы.
"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from typing import Callable

SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "port-log.py"
BOOT = b"rst:0x1 (POWERON_RESET),boot:0x1f (SPI_FAST_FLASH_BOOT)\r\nI (31) boot: ESP-IDF v5.5.3 2nd stage bootloader\r\n"


def wait_for(condition: Callable[[], bool], timeout: float = 10) -> None:
    deadline = time.monotonic() + timeout
    while not condition():
        if time.monotonic() > deadline:
            raise AssertionError("не дождались")
        time.sleep(0.05)


class PortCase(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.out = self.folder / "logs" / "boot.log"
        self.master, slave = os.openpty()
        self.port = os.ttyname(slave)
        # Ведомую сторону держим открытой: без неё запись в ведущую на macOS обрывается.
        self.addCleanup(os.close, slave)
        self.addCleanup(os.close, self.master)

    def start(self, *args: str) -> subprocess.Popen[str]:
        return subprocess.Popen(
            [sys.executable, str(SCRIPT), "--port", self.port, "--out", str(self.out), *args],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )


class Foreground(PortCase):
    def test_port_output_is_written_to_file_for_the_given_time(self) -> None:
        started = time.monotonic()
        process = self.start("--seconds", "2", "--wait")
        # Файл заводится, когда порт уже открыт и настроен: писать в порт раньше нельзя.
        wait_for(self.out.exists)
        os.write(self.master, BOOT)

        _, stderr = process.communicate(timeout=15)
        elapsed = time.monotonic() - started

        self.assertEqual(process.returncode, 0, stderr)
        self.assertEqual(self.out.read_bytes(), BOOT)
        self.assertGreaterEqual(elapsed, 2)
        self.assertLess(elapsed, 6)


def port_is_free(name: str) -> bool:
    """Порт свободен, если его можно занять целиком: запись держит его занятым, пока идёт."""
    import fcntl

    fd = os.open(name, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        return True
    except BlockingIOError:
        return False
    finally:
        os.close(fd)


class Background(PortCase):
    def test_capture_goes_to_background_and_frees_the_port_after_the_given_time(self) -> None:
        started = time.monotonic()
        process = self.start("--seconds", "2")
        stdout, stderr = process.communicate(timeout=15)
        returned = time.monotonic() - started

        # Скрипт вернулся сразу и сказал, куда пишет; запись идёт без него.
        self.assertEqual(process.returncode, 0, stderr)
        self.assertLess(returned, 1.5)
        self.assertIn(str(self.out), stdout)
        self.assertFalse(port_is_free(self.port))
        os.write(self.master, BOOT)

        wait_for(lambda: port_is_free(self.port))
        self.assertGreaterEqual(time.monotonic() - started, 2)
        self.assertEqual(self.out.read_bytes(), BOOT)


class MissingPort(PortCase):
    def test_missing_port_is_a_clear_error(self) -> None:
        self.port = "/dev/cu.usbserial-missing"

        _, stderr = self.start("--seconds", "1").communicate(timeout=15)

        self.assertIn("Порт /dev/cu.usbserial-missing не открылся", stderr)
        self.assertNotIn("Traceback", stderr)
        self.assertFalse(self.out.exists())

    def test_python_without_pyserial_is_a_clear_error(self) -> None:
        # Python без своих пакетов (-S): так скрипт запускают не из окружения ESP-IDF.
        result = subprocess.run(
            [sys.executable, "-S", str(SCRIPT), "--port", self.port, "--seconds", "1", "--wait"],
            capture_output=True, text=True, timeout=15,
        )

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Нет pyserial", result.stderr)
        self.assertNotIn("Traceback", result.stderr)


FAKE_SERIAL = '''\
"""Подставной pyserial: записывает, с какими настройками открыт порт, и ничего не читает."""
import json
import os
import time


class SerialException(Exception):
    pass


class Serial:
    def __init__(self, port=None, baudrate=9600, timeout=None, exclusive=None, **settings):
        self.port, self.baudrate, self.timeout, self.exclusive = port, baudrate, timeout, exclusive
        # Как у pyserial: при открытии линии включаются, если их не выключили заранее.
        self.dtr = True
        self.rts = True
        if port is not None:
            self.open()

    def open(self):
        state = {"port": self.port, "baudrate": self.baudrate, "dtr": self.dtr, "rts": self.rts}
        with open(os.environ["FAKE_SERIAL_RECORD"], "w") as record:
            json.dump(state, record)

    def read(self, size=1):
        time.sleep(self.timeout or 0.05)
        return b""

    def close(self):
        pass
'''


class ResetLines(unittest.TestCase):
    def test_port_is_opened_at_115200_with_reset_lines_off(self) -> None:
        # Псевдотерминал линий DTR и RTS не имеет, поэтому здесь вместо pyserial подставной модуль: он
        # запоминает состояние линий в момент открытия, когда настоящий мост перезапустил бы плату.
        import json

        with tempfile.TemporaryDirectory() as folder:
            fake = Path(folder) / "fake"
            (fake / "serial").mkdir(parents=True)
            (fake / "serial" / "__init__.py").write_text(FAKE_SERIAL, encoding="utf-8")
            record = Path(folder) / "opened.json"
            env = dict(os.environ, PYTHONPATH=str(fake), FAKE_SERIAL_RECORD=str(record))
            command = [sys.executable, str(SCRIPT), "--port", "/dev/cu.usbserial-test", "--seconds", "0.5"]
            result = subprocess.run(
                [*command, "--out", str(Path(folder) / "boot.log"), "--wait"],
                env=env, capture_output=True, text=True, timeout=15,
            )

            self.assertEqual(result.returncode, 0, result.stderr)
            opened = json.loads(record.read_text(encoding="utf-8"))
        self.assertEqual(opened, {"port": "/dev/cu.usbserial-test", "baudrate": 115200, "dtr": False, "rts": False})


if __name__ == "__main__":
    unittest.main()
