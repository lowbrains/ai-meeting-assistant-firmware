"""Все тесты одной командой (scripts/test.sh): набор падает, а не зеленеет, если проверять нечем или что-то не так.

Настоящий scripts/test.sh запускается только там, где он падает до прогона тестов. Остальные случаи проверяются
на временной копии: test.sh и обвязка тестов на C из репозитория, а тесты в ней придуманные.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TEST_SH = REPO / "scripts" / "test.sh"

C_TEST = """\
#include <stdlib.h>
#include "unity.h"

void setUp(void) {{}}
void tearDown(void) {{}}

static void test_case(void)
{{
    {body}
}}

int main(void)
{{
    UNITY_BEGIN();
    RUN_TEST(test_case);
    return UNITY_END();
}}
"""

PY_TEST = """\
import unittest


class Sample(unittest.TestCase):
    def test_case(self):
        {body}
"""


def run(script: Path, env: dict[str, str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run([str(script)], env=env, capture_output=True, text=True, timeout=300)


class Sandbox:
    """Временная копия: scripts/test.sh и обвязка тестов на C из репозитория, тесты придуманные."""

    def __init__(self, root: Path) -> None:
        self.root = root
        (root / "scripts").mkdir()
        shutil.copy2(TEST_SH, root / "scripts" / "test.sh")
        (root / "tests" / "host").mkdir(parents=True)
        shutil.copy2(REPO / "tests" / "host" / "CMakeLists.txt", root / "tests" / "host" / "CMakeLists.txt")
        (root / "tests" / "scripts").mkdir()

    def c_test(self, body: str, registered: bool = True) -> None:
        """Тест на C в своей папке; незарегистрированный лежит в папке, но не подключён в её CMakeLists.txt."""
        folder = self.root / "tests" / "host" / "sample"
        folder.mkdir()
        (folder / "test_sample.c").write_text(C_TEST.format(body=body), encoding="utf-8")
        (folder / "CMakeLists.txt").write_text("host_test(test_sample.c)\n" if registered else "", encoding="utf-8")

    def py_test(self, body: str) -> None:
        (self.root / "tests" / "scripts" / "test_sample.py").write_text(PY_TEST.format(body=body), encoding="utf-8")

    def run(self) -> subprocess.CompletedProcess[str]:
        return run(self.root / "scripts" / "test.sh", dict(os.environ))


class SandboxCase(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.sandbox = Sandbox(Path(folder.name))

    def assertGreen(self, result: subprocess.CompletedProcess[str]) -> None:
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def assertRed(self, result: subprocess.CompletedProcess[str], reason: str) -> None:
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(reason, result.stdout + result.stderr)


class Passing(SandboxCase):
    def test_passing_tests_make_the_suite_green(self) -> None:
        self.sandbox.c_test("TEST_ASSERT_EQUAL_INT(4, 2 + 2);")
        self.sandbox.py_test("self.assertEqual(2 + 2, 4)")

        self.assertGreen(self.sandbox.run())


class Failing(SandboxCase):
    def test_failed_c_test_fails_the_suite(self) -> None:
        self.sandbox.c_test("TEST_ASSERT_EQUAL_INT(5, 2 + 2);")
        self.sandbox.py_test("self.assertEqual(2 + 2, 4)")

        self.assertRed(self.sandbox.run(), "sample/test_sample")

    def test_failed_python_test_fails_the_suite(self) -> None:
        self.sandbox.c_test("TEST_ASSERT_EQUAL_INT(4, 2 + 2);")
        self.sandbox.py_test("self.assertEqual(2 + 2, 5)")

        self.assertRed(self.sandbox.run(), "FAILED (failures=1)")

    def test_memory_error_in_c_fails_the_suite(self) -> None:
        # Буфер в куче: границу массива на стеке ловит и проверка неопределённого поведения, а здесь нужна
        # именно проверка памяти. Индекс volatile, чтобы компилятор не увидел выход за границу заранее.
        self.sandbox.c_test(
            "char *buffer = malloc(4);\n    volatile int index = 4;\n    buffer[index] = 'x';\n    free(buffer);"
        )
        self.sandbox.py_test("self.assertEqual(2 + 2, 4)")

        self.assertRed(self.sandbox.run(), "AddressSanitizer")


class Empty(SandboxCase):
    def test_without_c_tests_the_suite_fails(self) -> None:
        self.sandbox.py_test("self.assertEqual(2 + 2, 4)")

        self.assertRed(self.sandbox.run(), "No tests were found")

    def test_without_python_tests_the_suite_fails(self) -> None:
        self.sandbox.c_test("TEST_ASSERT_EQUAL_INT(4, 2 + 2);")

        self.assertRed(self.sandbox.run(), "NO TESTS RAN")

    def test_c_test_file_left_out_of_the_build_fails_the_suite(self) -> None:
        self.sandbox.c_test("TEST_ASSERT_EQUAL_INT(4, 2 + 2);")
        (self.sandbox.root / "tests" / "host" / "sample" / "test_forgotten.c").write_text(
            C_TEST.format(body="TEST_ASSERT_EQUAL_INT(5, 2 + 2);"), encoding="utf-8"
        )
        self.sandbox.py_test("self.assertEqual(2 + 2, 4)")

        self.assertRed(self.sandbox.run(), "tests/host/sample/test_forgotten.c")

    def test_ignored_c_test_fails_the_suite(self) -> None:
        # Unity считает в коде выхода только упавшие тесты: пропущенный (TEST_IGNORE) прошёл бы как зелёный.
        self.sandbox.c_test('TEST_IGNORE_MESSAGE("нет стенда");')
        self.sandbox.py_test("self.assertEqual(2 + 2, 4)")

        self.assertRed(self.sandbox.run(), "1 Ignored")

    def test_skipped_python_test_fails_the_suite(self) -> None:
        self.sandbox.c_test("TEST_ASSERT_EQUAL_INT(4, 2 + 2);")
        self.sandbox.py_test('self.skipTest("нет стенда")')

        self.assertRed(self.sandbox.run(), "пропущен")


class WithoutEnvironment(unittest.TestCase):
    def test_without_esp_idf_the_suite_fails(self) -> None:
        with tempfile.TemporaryDirectory() as home:
            # Окружение ESP-IDF не включено, а в домашнем каталоге нет ~/esp/esp-adf, откуда его можно включить.
            env = {"PATH": "/usr/bin:/bin", "HOME": home}
            result = run(TEST_SH, env)

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Нет окружения ESP-IDF", result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
