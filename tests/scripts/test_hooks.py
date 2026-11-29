"""Хуки коммитов (scripts/hooks) и проверка словаря (scripts/check-words.py) на настоящих коммитах во временном
репозитории.

Словарь запрещённых слов лежит в домашнем каталоге, как у владельца; здесь каталог временный, а слова придуманные.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
HOOKS = SCRIPTS / "hooks"
WORD = "Рогаикопыта"
# Слово для словаря, пока WORD в него ещё не попало: так в репозиторий кладётся то, что словарь потом найдёт.
OTHER = "Пустоцвет"
# Поддельный поиск секретов находит эту метку в том, что уходит в коммит. Настоящий gitleaks проверяется
# в CI самопроверкой на подставном ключе; здесь проверяется, что хук его зовёт и слушается.
SECRET_MARK = "PLANTED-SECRET-MARK"
FAKE_GITLEAKS = f"""#!/bin/sh
echo "$@" >> "$GITLEAKS_CALLS"
git diff --cached | grep -q {SECRET_MARK} && exit 1
exit 0
"""


class Repo:
    """Рабочая копия с включёнными хуками и своим домашним каталогом, где лежит (или не лежит) словарь."""

    def __init__(self, root: Path) -> None:
        self.root = root / "repo"
        self.home = root / "home"
        self.root.mkdir()
        self.home.mkdir()
        self.bin = root / "bin"
        self.bin.mkdir()
        gitleaks = self.bin / "gitleaks"
        gitleaks.write_text(FAKE_GITLEAKS)
        gitleaks.chmod(0o755)
        self.gitleaks_calls = root / "gitleaks-calls.txt"
        self.env = {
            "PATH": f"{self.bin}{os.pathsep}{os.environ['PATH']}",
            "GITLEAKS_CALLS": str(self.gitleaks_calls),
            "HOME": str(self.home),
            "GIT_CONFIG_NOSYSTEM": "1",
            "GIT_AUTHOR_NAME": "Тест",
            "GIT_AUTHOR_EMAIL": "test@example.org",
            "GIT_COMMITTER_NAME": "Тест",
            "GIT_COMMITTER_EMAIL": "test@example.org",
        }
        self.git("init", "-q", "-b", "main")
        # Хуки включаются, как у владельца, одной настройкой; путь абсолютный, потому что scripts/ вне этой копии.
        self.git("config", "core.hooksPath", str(HOOKS))

    def git(self, *args: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(["git", *args], cwd=self.root, env=self.env, capture_output=True, text=True)

    @property
    def words_file(self) -> Path:
        return self.home / ".config" / "ai-meeting-assistant" / "forbidden-words.txt"

    def write_words(self, *lines: str) -> None:
        self.words_file.parent.mkdir(parents=True, exist_ok=True)
        self.words_file.write_text("".join(f"{line}\n" for line in lines), encoding="utf-8")

    def write(self, path: str, text: str) -> None:
        target = self.root / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding="utf-8")

    def commit(self, *paths: str, message: str = "Правка") -> subprocess.CompletedProcess[str]:
        if paths:
            self.git("add", "--", *paths)
        return self.git("commit", "-m", message)

    def commits(self) -> int:
        return int(self.git("rev-list", "--count", "HEAD").stdout)

    def check(self, *args: str, folder: str = ".") -> subprocess.CompletedProcess[str]:
        """Проверка вне коммита (--all, --range), запущенная из папки folder рабочей копии."""
        return subprocess.run(
            [str(SCRIPTS / "check-words.py"), *args], cwd=self.root / folder, env=self.env, capture_output=True, text=True
        )


class HookCase(unittest.TestCase):
    """Репозиторий с одним чистым коммитом и словарём из одного придуманного слова."""

    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.repo = Repo(Path(folder.name))
        self.repo.write_words(WORD)
        self.repo.write("README.md", "Первый коммит\n")
        result = self.repo.commit("README.md")
        self.assertEqual(result.returncode, 0, result.stderr)


class WordsInFiles(HookCase):
    def test_commit_with_dictionary_word_is_stopped(self) -> None:
        self.repo.write("docs/note.md", "Первая строка\nВстреча с Рогаикопыта в среду\n")

        result = self.repo.commit("docs/note.md")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("docs/note.md:2: Рогаикопыта", result.stderr)
        self.assertEqual(self.repo.commits(), 1)

    def test_word_is_found_in_any_case_with_any_ending_and_yo(self) -> None:
        self.repo.write_words("рогаикопыта", "Ёлкин")
        self.repo.write("a.md", "Отчёт для РОГАИКОПЫТАМИ\nПисьмо Елкину\n")

        result = self.repo.commit("a.md")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("a.md:1: рогаикопыта", result.stderr)
        self.assertIn("a.md:2: Ёлкин", result.stderr)

    def test_word_is_searched_from_the_start_of_a_word(self) -> None:
        # Короткое латинское сокращение попадается внутри хешей, с начала слова там его нет.
        self.repo.write_words("zrq")
        self.repo.write("dependencies.lock", "component_hash: 9b2f6ZRQx9w2\n")
        self.assertEqual(self.repo.commit("dependencies.lock").returncode, 0)

        self.repo.write("a.md", "Сервис ZRQ-2\n")
        self.assertIn("a.md:1: zrq", self.repo.commit("a.md").stderr)

    def test_entry_starting_with_a_sign_is_found_inside_a_word(self) -> None:
        self.repo.write_words("@рогаикопыта.рф")
        self.repo.write("a.md", "Почта ivanov@рогаикопыта.рф\n")

        self.assertIn("a.md:1: @рогаикопыта.рф", self.repo.commit("a.md").stderr)

    def test_what_goes_into_the_commit_is_checked_not_the_working_copy(self) -> None:
        self.repo.write("a.md", "Рогаикопыта\n")
        self.repo.git("add", "a.md")
        self.repo.write("a.md", "Чисто\n")
        self.assertIn("a.md:1: Рогаикопыта", self.repo.commit().stderr)

        self.repo.git("add", "a.md")
        self.repo.write("a.md", "Рогаикопыта\n")
        self.assertEqual(self.repo.commit().returncode, 0)

    def test_word_in_file_name_is_found(self) -> None:
        self.repo.write("docs/рогаикопыта-логотип.svg", "<svg/>\n")

        result = self.repo.commit("docs/рогаикопыта-логотип.svg")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("docs/рогаикопыта-логотип.svg (имя файла): Рогаикопыта", result.stderr)

    def test_binary_file_is_not_searched_but_named(self) -> None:
        # В двоичном файле короткое слово найдётся и случайно, а логотип словами не найти: такие файлы смотрят глазами.
        (self.repo.root / "logo.png").write_bytes(b"\x89PNG\r\n\x1a\n\x00\x00" + WORD.encode())

        result = self.repo.commit("logo.png")

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("logo.png", result.stderr)

    def test_first_commit_of_new_repository_is_checked(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        repo = Repo(Path(folder.name))
        repo.write_words(WORD)
        repo.write("a.md", "Рогаикопыта\n")

        self.assertIn("a.md:1: Рогаикопыта", repo.commit("a.md").stderr)

    def test_submodule_does_not_break_the_check(self) -> None:
        # Подмодуль git хранит ссылкой на чужой коммит, а не файлом; проверять в нём нечего.
        head = self.repo.git("rev-parse", "HEAD").stdout.strip()
        self.repo.git("update-index", "--add", "--cacheinfo", f"160000,{head},vendor/lib")
        self.repo.write("a.md", "Рогаикопыта\n")

        self.assertIn("a.md:1: Рогаикопыта", self.repo.commit("a.md").stderr)

    def test_merge_without_conflicts_is_checked(self) -> None:
        # Слияние без конфликтов git проверяет хуком pre-merge-commit, а не pre-commit.
        self.repo.write_words(OTHER)
        self.repo.git("checkout", "-q", "-b", "other")
        self.repo.write("b.md", "Рогаикопыта\n")
        self.assertEqual(self.repo.commit("b.md").returncode, 0)
        self.repo.git("checkout", "-q", "-")
        self.repo.write_words(WORD)

        result = self.repo.git("merge", "--no-ff", "-m", "Слияние", "other")

        self.assertIn("b.md:1: Рогаикопыта", result.stderr)
        self.assertEqual(self.repo.commits(), 1)


class SecretsInCommit(HookCase):
    def test_commit_with_secret_is_stopped(self) -> None:
        self.repo.write("config.txt", f"key = {SECRET_MARK}\n")
        result = self.repo.commit("config.txt")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(self.repo.commits(), 1)

    def test_secret_scan_checks_what_goes_into_the_commit(self) -> None:
        self.repo.write("notes.txt", "чисто\n")
        self.assertEqual(self.repo.commit("notes.txt").returncode, 0)
        calls = self.repo.gitleaks_calls.read_text()
        self.assertIn("--staged", calls)
        self.assertIn("--redact", calls)

    def test_merge_without_conflicts_is_scanned_for_secrets(self) -> None:
        self.repo.git("switch", "-q", "-c", "side")
        self.repo.write("side.txt", f"{SECRET_MARK}\n")
        self.repo.git("add", "side.txt")
        self.repo.git("-c", "core.hooksPath=/dev/null", "commit", "-q", "-m", "Сбоку")
        self.repo.git("switch", "-q", "main")
        self.repo.write("main.txt", "главная\n")
        self.repo.commit("main.txt")
        result = self.repo.git("merge", "--no-ff", "-m", "Слияние", "side")
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(self.repo.git("rev-list", "--merges", "--count", "HEAD").stdout.strip(), "0")

    def test_commit_is_stopped_without_gitleaks_instead_of_skipping_the_scan(self) -> None:
        # Только git, sh и Python теста: без gitleaks в PATH хук не пропускает коммит молча
        bare = self.repo.bin.parent / "bare-bin"
        bare.mkdir()
        (bare / "python3").symlink_to(sys.executable)
        (bare / "git").symlink_to(shutil.which("git"))
        path = os.pathsep.join([str(bare), "/usr/bin", "/bin"])
        self.assertIsNone(shutil.which("gitleaks", path=path), "gitleaks в системных папках: проверка не получится")
        self.repo.env["PATH"] = path
        self.repo.write("notes.txt", "чисто\n")
        result = self.repo.commit("notes.txt")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("gitleaks", result.stderr)


class WordsInMessage(HookCase):
    def test_commit_message_with_dictionary_word_is_stopped(self) -> None:
        self.repo.write("a.md", "Чисто\n")

        result = self.repo.commit("a.md", message="Правки по замечаниям\n\nПрислал Рогаикопыта")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("сообщение коммита:3: Рогаикопыта", result.stderr)
        self.assertEqual(self.repo.commits(), 1)

    def test_line_starting_with_hash_in_message_is_checked(self) -> None:
        # При commit -m и -F git оставляет строки с # в сообщении коммита.
        self.repo.write("a.md", "Чисто\n")

        result = self.repo.commit("a.md", message="Правка\n\n#3 Рогаикопыта")

        self.assertIn("сообщение коммита:3: Рогаикопыта", result.stderr)
        self.assertEqual(self.repo.commits(), 1)

    def test_diff_below_scissors_line_in_message_is_not_checked(self) -> None:
        # Коммит убирает слово из файла. С commit -v git пишет ниже линии отреза дифф, где это слово есть;
        # в сообщение коммита дифф не входит.
        self.repo.write_words(OTHER)
        self.repo.write("a.md", "Рогаикопыта\n")
        self.repo.commit("a.md")
        self.repo.write_words(WORD)
        self.repo.write("a.md", "Чисто\n")
        self.repo.git("add", "a.md")
        self.repo.git("config", "core.editor", "true")

        result = self.repo.git("commit", "-v", "-e", "-m", "Убрано лишнее слово")

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.repo.commits(), 3)


class SignaturesFromDictionary(HookCase):
    def test_phrase_from_dictionary_in_message_is_stopped(self) -> None:
        # Подписи ИИ-помощников лежат в словаре фразами и трейлерами; здесь вместо них придуманная подпись.
        self.repo.write_words(WORD, "Сделано вместе с", "Соавтор-робот:")
        self.repo.write("a.md", "Чисто\n")

        result = self.repo.commit("a.md", message="Правка\n\nСделано вместе с роботом\nСоавтор-робот: Пустоцвет")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("сообщение коммита:3: Сделано вместе с", result.stderr)
        self.assertIn("сообщение коммита:4: Соавтор-робот:", result.stderr)
        self.assertEqual(self.repo.commits(), 1)


class CommitRangeInCi(HookCase):
    """CI проверяет каждый коммит PR: коммит мог прийти с машины без хуков. Словарь приходит файлом из секрета,
    поэтому в домашнем каталоге его нет, а в журнал CI сами слова не печатаются."""

    def setUp(self) -> None:
        super().setUp()
        self.base = self.repo.git("rev-parse", "HEAD").stdout.strip()
        self.secret = self.repo.home.parent / "secret-words.txt"
        self.secret.write_text(f"# Словарь из секрета\n{WORD}\n", encoding="utf-8")
        self.repo.words_file.unlink()

    def commit_without_hooks(self, path: str | None, text: str = "", message: str = "Правка") -> None:
        if path is not None:
            self.repo.write(path, text)
            self.repo.git("add", "--", path)
        result = self.repo.git("-c", "core.hooksPath=/dev/null", "commit", "-q", "--allow-empty", "-m", message)
        self.assertEqual(result.returncode, 0, result.stderr)

    def check_range(self, *extra: str) -> subprocess.CompletedProcess[str]:
        return self.repo.check("--words", str(self.secret), "--range", f"{self.base}..HEAD", *extra)

    def test_words_in_files_and_messages_of_every_commit_are_found(self) -> None:
        self.commit_without_hooks("docs/a.md", "Встреча с Рогаикопыта\n")
        self.commit_without_hooks(None, message="Правка\n\nПрислал Рогаикопыта")
        first, second = self.repo.git("rev-list", "--reverse", "--abbrev-commit", f"{self.base}..HEAD").stdout.split()

        result = self.check_range()

        self.assertNotEqual(result.returncode, 0)
        self.assertIn(f"{first} docs/a.md:1: Рогаикопыта", result.stderr)
        self.assertIn(f"{second} сообщение:3: Рогаикопыта", result.stderr)

    def test_word_removed_later_in_the_range_is_still_found(self) -> None:
        # Промежуточные коммиты PR остаются на GitHub и после слияния.
        self.commit_without_hooks("docs/a.md", "Встреча с Рогаикопыта\n")
        self.commit_without_hooks("docs/a.md", "Чисто\n")

        self.assertIn("docs/a.md:1: Рогаикопыта", self.check_range().stderr)

    def test_clean_range_passes(self) -> None:
        self.commit_without_hooks("docs/a.md", "Чисто\n")

        result = self.check_range()

        self.assertEqual(result.returncode, 0, result.stderr)

    def test_empty_range_fails(self) -> None:
        # Пустой диапазон значит, что CI передал не те коммиты: проверять нечего, и это ошибка, а не успех.
        result = self.check_range()

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("нет коммитов", result.stderr)

    def test_redacted_report_shows_dictionary_line_instead_of_the_word(self) -> None:
        self.commit_without_hooks("docs/рогаикопыта.md", "Встреча с Рогаикопытами\n")

        result = self.check_range("--redact")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("docs/***.md:1: строка словаря 2", result.stderr)
        self.assertNotIn(WORD.casefold(), result.stderr.casefold())

    def test_whole_tree_is_checked_with_dictionary_from_secret(self) -> None:
        self.commit_without_hooks("docs/a.md", "Встреча с Рогаикопыта\n")

        result = self.repo.check("--words", str(self.secret), "--all", "--redact")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("docs/a.md:1: строка словаря 2", result.stderr)


class PushToMain(HookCase):
    """В main только через PR с зелёными проверками: прямой пуш в main хук не выпускает."""

    def setUp(self) -> None:
        super().setUp()
        remote = self.repo.home.parent / "remote.git"
        subprocess.run(["git", "init", "-q", "--bare", str(remote)], check=True, capture_output=True)
        self.repo.git("remote", "add", "origin", str(remote))
        self.remote = remote

    def remote_branches(self) -> list[str]:
        result = subprocess.run(
            ["git", "for-each-ref", "--format=%(refname:short)", "refs/heads"],
            cwd=self.remote, capture_output=True, text=True, check=True,
        )
        return result.stdout.split()

    def test_push_to_main_is_refused(self) -> None:
        for refspec in ("main", "HEAD:main", "HEAD:refs/heads/main"):
            with self.subTest(refspec):
                result = self.repo.git("push", "-q", "origin", refspec)

                self.assertNotEqual(result.returncode, 0)
                self.assertIn("scripts/merge.sh", result.stderr)
                self.assertEqual(self.remote_branches(), [])

    def test_push_of_a_work_branch_passes(self) -> None:
        self.repo.git("checkout", "-q", "-b", "chore/work")

        result = self.repo.git("push", "-q", "origin", "chore/work")

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.remote_branches(), ["chore/work"])


class WholeRepository(HookCase):
    def setUp(self) -> None:
        # Слово попало в репозиторий раньше, чем в словарь: так бывает после пополнения словаря.
        super().setUp()
        self.repo.write_words(OTHER)
        self.repo.write("docs/old.md", "Старая заметка\nРогаикопыта\n")
        self.repo.write("src/app.c", "int x = 1;\n")
        self.assertEqual(self.repo.commit("docs/old.md", "src/app.c").returncode, 0)
        self.repo.write_words(WORD)

    def test_all_files_of_repository_are_checked_on_request(self) -> None:
        result = self.repo.check("--all")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("docs/old.md:2: Рогаикопыта", result.stderr)

    def test_all_files_are_checked_from_a_subfolder_too(self) -> None:
        self.assertIn("docs/old.md:2: Рогаикопыта", self.repo.check("--all", folder="src").stderr)


class Dictionary(HookCase):
    def test_commit_without_dictionary_is_stopped(self) -> None:
        # Проверять нечем, значит коммит стоит: молчаливый пропуск пустил бы название в репозиторий.
        self.repo.words_file.unlink()
        self.repo.write("a.md", "Рогаикопыта\n")

        result = self.repo.commit("a.md")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn(f"Нет словаря запрещённых слов {self.repo.words_file}", result.stderr)
        self.assertEqual(self.repo.commits(), 1)

    def test_commit_with_dictionary_without_words_is_stopped(self) -> None:
        self.repo.write_words("# Название компании", "")
        self.repo.write("a.md", "Рогаикопыта\n")

        result = self.repo.commit("a.md")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn(f"В словаре {self.repo.words_file} нет слов", result.stderr)
        self.assertEqual(self.repo.commits(), 1)

    def test_dictionary_not_in_utf8_stops_commit_with_a_clear_reason(self) -> None:
        self.repo.words_file.write_bytes("Рогаикопыта\n".encode("cp1251"))
        self.repo.write("a.md", "Чисто\n")

        result = self.repo.commit("a.md")

        self.assertNotEqual(result.returncode, 0)
        self.assertIn(f"Словарь {self.repo.words_file} не в кодировке UTF-8", result.stderr)
        self.assertNotIn("Traceback", result.stderr)


if __name__ == "__main__":
    unittest.main()
