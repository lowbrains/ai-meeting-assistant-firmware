#!/usr/bin/env python3
"""Проверка по словарю запрещённых слов: перед коммитом и в CI.

Словарь лежит вне репозитория: ~/.config/ai-meeting-assistant/forbidden-words.txt, по слову или фразе в строке.
Нет словаря или в нём нет слов, значит проверять нечем, и проверка останавливается.
Проверяется то, что уйдёт в коммит: подготовленные файлы, а не рабочая копия. Сообщение коммита тем же
словарём проверяет хук commit-msg. В словаре и подписи ИИ-помощников: автор коммитов только владелец.

Скрипт зовут хуки репозитория (scripts/hooks); включить их в рабочей копии один раз:
  git config core.hooksPath scripts/hooks
Все файлы репозитория, например после пополнения словаря: scripts/check-words.py --all
Каждый коммит диапазона, как в CI: scripts/check-words.py --range main..HEAD
В CI словарь приходит файлом из секрета (--words), а отчёт не печатает самих слов (--redact).
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

WORDS = Path.home() / ".config" / "ai-meeting-assistant" / "forbidden-words.txt"
STOPPED = "Коммит остановлен: в нём слова из словаря запрещённых слов. Уберите их, обходить проверку нельзя."
# Линия отреза из git commit -v: ниже неё git пишет дифф, а не сообщение.
SCISSORS = "# ------------------------ >8 ------------------------"
# Режим подмодуля: в индексе ссылка на чужой коммит, а не файл.
GITLINK = "160000"


class File(NamedTuple):
    path: str
    blob: str  # объект git с содержимым файла


class Entry(NamedTuple):
    line: int  # строка словаря: по ней слово находят, когда отчёт его не показывает
    word: str


def git(*args: str) -> bytes:
    return subprocess.run(["git", *args], check=True, capture_output=True).stdout


def plain(text: str) -> str:
    """Текст для сравнения: без регистра и без разницы между е и ё."""
    return text.casefold().replace("ё", "е")


def found(word: str, line: str) -> bool:
    """Слово начинает какое-нибудь слово строки; окончание любое. Запись со знака в начале, например
    почтовый домен «@...», ищется где угодно."""
    start = line.find(word)
    while start != -1:
        if start == 0 or not line[start - 1].isalnum() or not word[0].isalnum():
            return True
        start = line.find(word, start + 1)
    return False


def word_pattern(word: str) -> re.Pattern[str]:
    """Слово в любом регистре и с е или ё на месте любой из них, где угодно в тексте."""
    return re.compile("".join("[её]" if char == "е" else re.escape(char) for char in plain(word)), re.IGNORECASE)


def read_words(path: Path) -> list[Entry]:
    """Слова словаря; пустые строки и строки с # пропускаются. Нет словаря или в нём нет слов, значит
    проверять нечем: проверка останавливается, а не пропускает молча."""
    if not path.is_file():
        raise SystemExit(
            f"Нет словаря запрещённых слов {path}: проверять нечем. "
            "Создайте его, по слову или фразе в строке (README, раздел «Хуки и словарь»)."
        )
    try:
        text = path.read_text(encoding="utf-8-sig")
    except UnicodeDecodeError:
        raise SystemExit(f"Словарь {path} не в кодировке UTF-8: пересохраните его в UTF-8.")
    lines = enumerate((line.strip() for line in text.splitlines()), start=1)
    entries = [Entry(number, line) for number, line in lines if line and not line.startswith("#")]
    if not entries:
        raise SystemExit(f"В словаре {path} нет слов: проверять нечем.")
    return entries


class Check:
    """Поиск слов словаря. С redact отчёт называет строку словаря вместо слова и прячет слово
    в путях файлов: журнал CI не должен пересказывать словарь."""

    def __init__(self, entries: list[Entry], redact: bool) -> None:
        self.entries = entries
        self.redact = redact

    def matches(self, text: str) -> list[str]:
        """Слова словаря, которые есть в тексте, так, как их можно показать в отчёте."""
        text = plain(text)
        return [self.name(entry) for entry in self.entries if found(plain(entry.word), text)]

    def name(self, entry: Entry) -> str:
        return f"строка словаря {entry.line}" if self.redact else entry.word

    def shown(self, path: str) -> str:
        if self.redact:
            for entry in self.entries:
                path = word_pattern(entry.word).sub("***", path)
        return path

    def files(self, files: list[File], where: str = "") -> list[str]:
        findings, binary = [], []
        for file in files:
            path = where + self.shown(file.path)
            findings += [f"  {path} (имя файла): {name}" for name in self.matches(file.path)]
            content = git("cat-file", "blob", file.blob)
            # Как у самого git: нулевой байт в начале файла значит, что файл двоичный.
            if b"\0" in content[:8000]:
                binary.append(path)
                continue
            for number, line in enumerate(content.decode("utf-8", errors="replace").splitlines(), start=1):
                findings += [f"  {path}:{number}: {name}" for name in self.matches(line)]
        if binary:
            print("Двоичные файлы словами не проверены, посмотрите их сами:", *binary, sep="\n  ", file=sys.stderr)
        return findings

    def message(self, text: str, where: str) -> list[str]:
        """Сообщение коммита до линии отреза. Строки с # тоже проверяются: при commit -m git их оставляет."""
        findings = []
        for number, line in enumerate(text.splitlines(), start=1):
            if line == SCISSORS:
                break
            findings += [f"  {where}:{number}: {name}" for name in self.matches(line)]
        return findings


def empty_tree() -> str:
    return git("hash-object", "-t", "tree", "/dev/null").decode().strip()


def staged_base() -> str:
    """С чем сравнивать подготовленное: с HEAD, а у первого коммита с пустым деревом."""
    try:
        git("rev-parse", "-q", "--verify", "HEAD")
        return "HEAD"
    except subprocess.CalledProcessError:
        return empty_tree()


def raw_files(output: bytes) -> list[File]:
    """Файлы из вывода git diff --raw -z, кроме подмодулей."""
    fields = output.decode("utf-8", errors="replace").split("\0")
    files = []
    # Запись: ":старый_режим новый_режим старый_объект новый_объект вид", затем путь.
    for header, path in zip(fields[0::2], fields[1::2]):
        _, mode, _, blob, _ = header.split(" ")
        if mode != GITLINK:
            files.append(File(path, blob))
    return files


def staged() -> list[File]:
    """Подготовленные к коммиту файлы, кроме удалённых и подмодулей."""
    output = git("diff", "--cached", "--raw", "-z", "--no-abbrev", "--no-renames", "--diff-filter=d", staged_base())
    return raw_files(output)


def tracked() -> list[File]:
    """Все файлы репозитория, как они лежат в индексе, кроме подмодулей."""
    # «:/» и --full-name: весь репозиторий от корня, даже если проверку запустили из подпапки.
    entries = git("ls-files", "--stage", "-z", "--full-name", "--", ":/").decode("utf-8", errors="replace").split("\0")
    files = []
    # Запись: "режим объект стадия", табуляция, путь.
    for entry in filter(None, entries):
        header, path = entry.split("\t", 1)
        mode, blob, _ = header.split(" ")
        if mode != GITLINK:
            files.append(File(path, blob))
    return files


def commits(spec: str) -> list[str]:
    """Коммиты диапазона по порядку. Пустой диапазон значит, что передали не те коммиты: это ошибка."""
    try:
        shas = git("rev-list", "--reverse", "--abbrev-commit", spec).decode().split()
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"Диапазон {spec} не читается: {error.stderr.decode(errors='replace').strip()}")
    if not shas:
        raise SystemExit(f"В диапазоне {spec} нет коммитов: проверять нечего, диапазон передан неверно.")
    return shas


def changed(commit: str) -> list[File]:
    """Файлы, которые коммит добавил или изменил; у слияния то, что оно принесло в ветку (от первого родителя)."""
    parents = git("rev-list", "--parents", "-n", "1", commit).decode().split()[1:]
    base = parents[0] if parents else empty_tree()
    return raw_files(git("diff-tree", "-r", "--raw", "-z", "--no-abbrev", "--no-renames", "--diff-filter=d", base, commit))


def check_range(check: Check, spec: str) -> list[str]:
    findings = []
    for sha in commits(spec):
        message = git("log", "-1", "--format=%B", sha).decode("utf-8", errors="replace")
        findings += check.message(message, f"{sha} сообщение")
        findings += check.files(changed(sha), f"{sha} ")
    return findings


def report(title: str, findings: list[str]) -> int:
    if not findings:
        return 0
    print(title, *findings, sep="\n", file=sys.stderr)
    return 1


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Проверка по словарю запрещённых слов.")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--all", action="store_true", help="все файлы репозитория, например после пополнения словаря")
    mode.add_argument("--message", type=Path, metavar="ФАЙЛ", help="сообщение коммита (так зовёт хук commit-msg)")
    mode.add_argument("--range", metavar="ДИАПАЗОН", help="каждый коммит диапазона, например main..HEAD (так проверяет CI)")
    parser.add_argument("--words", type=Path, default=WORDS, metavar="ФАЙЛ", help=f"словарь, по умолчанию {WORDS}")
    parser.add_argument("--redact", action="store_true", help="строка словаря вместо слова в отчёте (журнал CI)")
    args = parser.parse_args(argv)

    check = Check(read_words(args.words), args.redact)
    if args.message:
        text = args.message.read_text(encoding="utf-8", errors="replace")
        return report(STOPPED, check.message(text, "сообщение коммита"))
    if args.all:
        return report("Запрещённые слова в файлах репозитория:", check.files(tracked()))
    if args.range:
        return report(f"Запрещённые слова в коммитах {args.range}:", check_range(check, args.range))
    return report(STOPPED, check.files(staged()))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
