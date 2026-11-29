#!/usr/bin/env bash
# Слияние PR в main, только если все проверки CI зелёные. Тариф GitHub для приватного репозитория правил ветки
# не даёт, поэтому правило держит этот скрипт, а прямой пуш в main останавливает хук pre-push.
# PR сливается сжатием в один коммит, причём тот коммит, чьи проверки прочитаны; ветка после слияния удаляется.
# Сообщение коммита в main одна строка: заголовок PR и его номер; её проверяет тот же словарь запрещённых слов.
#   scripts/merge.sh <номер PR>
set -euo pipefail
pr=${1:?"Нужен номер PR: scripts/merge.sh 12"}

head=$(gh pr view "$pr" --json headRefOid --jq .headRefOid)
# Пока проверки идут, gh выходит с кодом 8: решение принимается по тексту ответа, а не по коду.
checks=$(gh pr checks "$pr" --json name,bucket 2>&1) || true

CHECKS="$checks" python3 - <<'PY'
import json
import os
import sys

# Задания .github/workflows/checks.yml: без любого из них PR не сливается, даже если остальные зелёные.
REQUIRED = ("Тесты", "Сборка прошивки", "Поиск секретов", "Словарь запрещённых слов", "Анализ кода")

text = os.environ["CHECKS"]
try:
    checks = json.loads(text)
except ValueError:
    sys.exit(f"PR не сливается: проверки не прочитаны ({text.strip()})")
reported = {check["name"] for check in checks}
problems = [f"{name}: нет проверки" for name in REQUIRED if name not in reported]
problems += [f"{check['name']}: {check['bucket']}" for check in checks if check["bucket"] != "pass"]
if problems:
    sys.exit("PR не сливается, не все проверки зелёные:\n  " + "\n  ".join(problems))
PY

# Рабочие коммиты ветки CI уже проверил, а заголовок PR нет: он уходит в main сообщением коммита.
subject="$(gh pr view "$pr" --json title --jq .title) (#$pr)"
message=$(mktemp)
trap 'rm -f "$message"' EXIT
printf '%s\n' "$subject" > "$message"
if ! "$(dirname "$0")/check-words.py" --message "$message"; then
  echo "PR не сливается: его заголовок уйдёт в main сообщением коммита, поправьте заголовок на GitHub" >&2
  exit 1
fi

gh pr merge "$pr" --squash --delete-branch --match-head-commit "$head" --subject "$subject" --body ""
