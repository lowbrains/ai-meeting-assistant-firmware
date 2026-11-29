"""Правила CI (.github/workflows): что запускается на каждый PR и как защищены сами проверки.

Файлы workflow читаются как текст: так проверка не зависит от пакетов YAML, а правила простые.
"""

from __future__ import annotations

import ast
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
WORKFLOWS = REPO / ".github" / "workflows"
FULL_SHA = re.compile(r"@[0-9a-f]{40}(\s|$)")
DIGEST = re.compile(r"@sha256:[0-9a-f]{64}(\s|$)")


def workflows() -> dict[str, list[str]]:
    return {path.name: path.read_text(encoding="utf-8").splitlines() for path in sorted(WORKFLOWS.glob("*.y*ml"))}


def indent(line: str) -> int:
    return len(line) - len(line.lstrip())


def step_lines(lines: list[str], index: int) -> list[str]:
    """Строки шага, которому принадлежит строка index: от «- » шага до следующего шага того же уровня."""
    start = index
    while not lines[start].lstrip().startswith("- "):
        start -= 1
    level = indent(lines[start])
    end = start + 1
    while end < len(lines) and (not lines[end].strip() or indent(lines[end]) > level):
        end += 1
    return lines[start:end]


class Workflows(unittest.TestCase):
    def setUp(self) -> None:
        self.files = workflows()
        self.assertTrue(self.files, f"нет файлов workflow в {WORKFLOWS}")

    def lines(self) -> list[tuple[str, int, str]]:
        return [(name, number, line) for name, lines in self.files.items() for number, line in enumerate(lines, 1)]

    def test_actions_are_pinned_by_full_commit_hash(self) -> None:
        # Тег действия можно перевесить на другой код, хеш коммита нельзя.
        for name, number, line in self.lines():
            if re.match(r"\s*(- )?uses:", line):
                with self.subTest(f"{name}:{number}"):
                    self.assertRegex(line, FULL_SHA)

    def test_images_are_pinned_by_digest(self) -> None:
        # Под той же версией образа могут выложить другое содержимое, под тем же хешем sha256 нет.
        images = [(name, number, line) for name, number, line in self.lines() if re.match(r"\s*(image|\w+_IMAGE):", line)]
        self.assertTrue(images, "образы не найдены: их объявляют ключом image: или переменной *_IMAGE:")
        for name, number, line in images:
            with self.subTest(f"{name}:{number}"):
                self.assertRegex(line, DIGEST)

    def test_token_is_read_only(self) -> None:
        for name, lines in self.files.items():
            with self.subTest(name):
                text = "\n".join(lines)
                self.assertRegex(text, r"(?m)^permissions:\n\s+contents: read$")
                self.assertNotRegex(text, r":\s*write\b")

    def test_checkout_does_not_keep_credentials(self) -> None:
        for name, lines in self.files.items():
            for index, line in enumerate(lines):
                if "actions/checkout@" in line:
                    with self.subTest(f"{name}:{index + 1}"):
                        self.assertIn("persist-credentials: false", [part.strip() for part in step_lines(lines, index)])

    def test_pull_requests_run_without_secrets_of_the_target_branch(self) -> None:
        # pull_request_target отдал бы коду из PR токен с правами и секреты репозитория.
        for name, lines in self.files.items():
            with self.subTest(name):
                self.assertNotIn("pull_request_target", "\n".join(lines))

    def test_every_pull_request_runs_tests_build_secret_scan_dictionary_and_code_analysis(self) -> None:
        text = "\n".join("\n".join(lines) for lines in self.files.values())
        self.assertRegex(text, r"(?m)^on:\n\s+pull_request:")
        for command in (
            "scripts/test.sh",
            "scripts/ci-build.sh",
            "tests/secrets/test_check_secrets.sh",
            "scripts/check-secrets.sh",
            "scripts/check-words.py",
            "secrets.FORBIDDEN_WORDS",
            "scripts/check-code.sh tests/code/planted_overrun.c",
            "CPPCHECK_VERSION",
        ):
            with self.subTest(command):
                self.assertIn(command, text)


class MergeGate(unittest.TestCase):
    def test_merge_script_requires_exactly_the_jobs_of_the_checks_workflow(self) -> None:
        # Переименованное задание без правки scripts/merge.sh остановило бы любое слияние, а пропавшее из списка
        # задание сливалось бы без проверки: список в скрипте и задания в workflow совпадают.
        script = (REPO / "scripts" / "merge.sh").read_text(encoding="utf-8")
        required = ast.literal_eval(re.search(r"^REQUIRED = (\(.*\))$", script, re.M).group(1))
        checks = (WORKFLOWS / "checks.yml").read_text(encoding="utf-8")
        jobs = re.findall(r"^    name: (.+)$", checks, re.M)

        self.assertEqual(sorted(required), sorted(jobs))


if __name__ == "__main__":
    unittest.main()
