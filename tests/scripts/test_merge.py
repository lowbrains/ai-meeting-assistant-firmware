"""Слияние PR в main (scripts/merge.sh) только со всеми зелёными проверками CI.

Вместо GitHub подставной gh: на чтение PR он отвечает заготовками в том же виде, что настоящий
(gh pr checks --json name,bucket), а вызовы записывает, чтобы было видно, сливал скрипт или нет.
"""

from __future__ import annotations

import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "merge.sh"
HEAD = "4f1c2b9d8e7a6f5c4b3a29180716253443526170"
TITLE = "Репозиторий по стандарту"
WORD = "Рогаикопыта"
REQUIRED = ("Тесты", "Сборка прошивки", "Поиск секретов", "Словарь запрещённых слов", "Анализ кода")

FAKE_GH = '''\
#!/usr/bin/env python3
"""Подставной gh: отвечает на чтение PR заготовками из окружения и записывает все вызовы."""
import json
import os
import sys

args = sys.argv[1:]
with open(os.environ["FAKE_GH_LOG"], "a", encoding="utf-8") as log:
    log.write(json.dumps(args, ensure_ascii=False) + "\\n")
if args[:2] == ["pr", "view"]:
    print(os.environ["FAKE_GH_TITLE"] if "title" in args else os.environ["FAKE_GH_HEAD"])
elif args[:2] == ["pr", "checks"]:
    checks = os.environ.get("FAKE_GH_CHECKS")
    if checks is None:
        sys.exit("no checks reported on the 'chore/work' branch")
    print(checks)
    # Как настоящий gh: код 8, пока проверки идут.
    if any(check["bucket"] == "pending" for check in json.loads(checks)):
        sys.exit(8)
elif args[:2] != ["pr", "merge"]:
    sys.exit(f"подставной gh не знает команду {args}")
'''


class MergeCase(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        gh = self.folder / "gh"
        gh.write_text(FAKE_GH, encoding="utf-8")
        gh.chmod(0o755)
        self.log = self.folder / "gh.log"
        self.env = dict(os.environ, PATH=f"{self.folder}{os.pathsep}{os.environ['PATH']}")
        self.env.update(FAKE_GH_LOG=str(self.log), FAKE_GH_HEAD=HEAD, FAKE_GH_TITLE=TITLE, HOME=str(self.folder))
        words = self.folder / ".config" / "ai-meeting-assistant" / "forbidden-words.txt"
        words.parent.mkdir(parents=True)
        words.write_text(f"{WORD}\n", encoding="utf-8")

    def checks(self, **buckets: str) -> None:
        """Проверки PR: все пять зелёные, кроме перечисленных (имя проверки: её состояние)."""
        states = {name: "pass" for name in REQUIRED}
        states.update(buckets)
        self.env["FAKE_GH_CHECKS"] = json.dumps(
            [{"name": name, "bucket": bucket} for name, bucket in states.items() if bucket], ensure_ascii=False
        )

    def merge(self) -> subprocess.CompletedProcess[str]:
        return subprocess.run([str(SCRIPT), "12"], env=self.env, capture_output=True, text=True, timeout=30)

    def calls(self) -> list[list[str]]:
        if not self.log.exists():
            return []
        return [json.loads(line) for line in self.log.read_text(encoding="utf-8").splitlines()]

    def merges(self) -> list[list[str]]:
        return [call for call in self.calls() if call[:2] == ["pr", "merge"]]


class Green(MergeCase):
    def test_pr_with_all_checks_green_is_merged_as_one_commit_of_the_checked_head(self) -> None:
        self.checks()

        result = self.merge()

        self.assertEqual(result.returncode, 0, result.stderr)
        # В main уходит одна строка: заголовок PR с номером, без списка рабочих коммитов ветки.
        self.assertEqual(
            self.merges(),
            [["pr", "merge", "12", "--squash", "--delete-branch", "--match-head-commit", HEAD,
              "--subject", f"{TITLE} (#12)", "--body", ""]],
        )


class NotGreen(MergeCase):
    def assertRefused(self, reason: str) -> None:
        result = self.merge()

        self.assertNotEqual(result.returncode, 0)
        self.assertIn(reason, result.stderr)
        self.assertEqual(self.merges(), [])

    def test_pr_with_a_check_still_running_is_not_merged(self) -> None:
        self.checks(**{"Сборка прошивки": "pending"})

        self.assertRefused("Сборка прошивки: pending")

    def test_pr_with_a_failed_check_is_not_merged(self) -> None:
        self.checks(**{"Поиск секретов": "fail"})

        self.assertRefused("Поиск секретов: fail")

    def test_pr_without_one_of_the_checks_is_not_merged(self) -> None:
        # Проверка, которая не запустилась (её задание ещё не создано или удалено из workflow), ничего не доказала.
        self.checks(**{"Словарь запрещённых слов": ""})

        self.assertRefused("Словарь запрещённых слов: нет проверки")

    def test_pr_without_any_checks_is_not_merged(self) -> None:
        self.assertRefused("no checks reported")

    def test_pr_with_dictionary_word_in_title_is_not_merged(self) -> None:
        # Заголовок PR становится сообщением коммита в main, поэтому проверяется тем же словарём.
        self.checks()
        self.env["FAKE_GH_TITLE"] = f"Правки для {WORD}"

        self.assertRefused(f"сообщение коммита:1: {WORD}")


if __name__ == "__main__":
    unittest.main()
