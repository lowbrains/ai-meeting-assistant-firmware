#!/usr/bin/env bash
# Все тесты одной командой: логика прошивки на C (на компьютере, без платы) и скрипты репозитория на Python.
# Нужно только окружение ESP-IDF: оно даёт Unity, cmake и Python с pyserial. Если оно не включено, скрипт
# включает его из ESP-ADF в ~/esp/esp-adf (или $ADF_PATH); нет и его, значит набор падает, а не зеленеет.
# Так же тесты запускает каждый PR (.github/workflows/checks.yml).
set -uo pipefail
cd "$(dirname "$0")/.."

fail() {
  echo "$1" >&2
  exit 1
}

# Окружение уже включено (idf.py в PATH), задан IDF_PATH (образ Espressif в CI) или есть ESP-ADF в ~/esp.
if ! command -v idf.py >/dev/null 2>&1; then
  if [ -n "${IDF_PATH:-}" ] && [ -f "$IDF_PATH/export.sh" ]; then
    export_sh="$IDF_PATH/export.sh"
  else
    export_sh="${ADF_PATH:-$HOME/esp/esp-adf}/export.sh"
  fi
  [ -f "$export_sh" ] || fail "Нет окружения ESP-IDF: не найден $export_sh. Установка: README, раздел «Окружение»."
  # Скрипты окружения Espressif не рассчитаны на set -u.
  set +u
  # shellcheck disable=SC1090
  . "$export_sh" >/dev/null 2>&1 || fail "Окружение ESP-IDF не включилось: $export_sh"
  set -u
fi
command -v cmake >/dev/null 2>&1 || fail "Нет cmake в окружении ESP-IDF"
python -c "import serial" 2>/dev/null || fail "Нет pyserial в Python окружения ESP-IDF"

status=0

echo "== Логика прошивки на C"
build=build/host-tests
if cmake -S tests/host -B "$build" >/dev/null && cmake --build "$build" --parallel >/dev/null; then
  ctest --test-dir "$build" --output-on-failure --no-tests=error || status=1
  # Файл теста, который забыли подключить к сборке, молча не запускался бы.
  registered=$(ctest --test-dir "$build" -N | sed -n 's/^ *Test *#[0-9]*: //p')
  while IFS= read -r file; do
    name="$(basename "$(dirname "$file")")/$(basename "$file" .c)"
    if ! printf '%s\n' "$registered" | grep -qxF "$name"; then
      echo "Тест на C не подключён к сборке: $file (нужна строка host_test в CMakeLists.txt его папки)" >&2
      status=1
    fi
  done < <(find tests/host -name "test_*.c" | sort)
else
  echo "Тесты на C не собрались" >&2
  status=1
fi

echo "== Скрипты репозитория"
python_log=$(mktemp)
trap 'rm -f "$python_log"' EXIT
PYTHONDONTWRITEBYTECODE=1 python -m unittest discover -s tests/scripts -p "test_*.py" 2>&1 | tee "$python_log"
[ "${PIPESTATUS[0]}" -eq 0 ] || status=1
# Пропущенный тест ничего не проверил: итог unittest вида «OK (skipped=1)» набор не проходит.
if tail -n 1 "$python_log" | grep -q "skipped="; then
  echo "Есть пропущенные тесты на Python: пропуск проверкой не считается" >&2
  status=1
fi

if [ "$status" -eq 0 ]; then echo "== Все тесты прошли"; else echo "== Есть упавшие тесты"; fi
exit "$status"
