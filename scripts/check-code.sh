#!/usr/bin/env bash
# Анализ нашего кода на C (cppcheck): выход за границы, утечки, неопределённое поведение, переносимость.
# Чужой код (ESP-IDF, ESP-ADF, компоненты реестра) не анализируется: проверяются main и components.
#   scripts/check-code.sh                      наш код; код 0: замечаний нет
#   scripts/check-code.sh tests/code/planted_overrun.c   самопроверка: анализ обязан найти ошибку
# CI закрепляет версию анализатора переменной CPPCHECK_VERSION: другая версия останавливает проверку.
# На Mac: brew install cppcheck.
set -euo pipefail
cd "$(dirname "$0")/.."

if ! command -v cppcheck >/dev/null 2>&1; then
  echo "Нет cppcheck: brew install cppcheck (в CI ставится в задании «Анализ кода»)" >&2
  exit 1
fi
if [ -n "${CPPCHECK_VERSION:-}" ]; then
  actual=$(cppcheck --version)
  if [ "$actual" != "Cppcheck $CPPCHECK_VERSION" ]; then
    echo "Версия анализатора $actual, а закреплена $CPPCHECK_VERSION" >&2
    exit 1
  fi
fi

targets=("$@")
if [ ${#targets[@]} -eq 0 ]; then
  targets=(main components)
fi
includes=()
for dir in components/*/include; do
  includes+=(-I "$dir")
done
# Заголовков ESP-IDF анализатор не видит, поэтому их отсутствие не замечание
cppcheck --enable=warning,portability --error-exitcode=1 --inline-suppr --std=c17 --quiet \
  --suppress=missingIncludeSystem "${includes[@]}" "${targets[@]}"
echo "Анализ кода: замечаний нет (${targets[*]})"
