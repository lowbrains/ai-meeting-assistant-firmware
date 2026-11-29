#!/usr/bin/env bash
# Сборка прошивки, как в CI: ESP-IDF v5.5.3 из образа Espressif и ESP-ADF v2.8 по закреплённому коммиту,
# с выдуманными настройками устройства.
# В CI скрипт работает внутри образа espressif/idf из корня репозитория (.github/workflows/checks.yml).
# На Mac с уже установленным ESP-ADF: ADF_DIR=~/esp/esp-adf scripts/ci-build.sh
# Сборка не проходит, если ESP-ADF не на закреплённом коммите, если в нашем коде есть предупреждения
# компилятора или если сборка поменяла dependencies.lock, которым закреплены компоненты реестра Espressif.
set -euo pipefail
cd "$(dirname "$0")/.."

adf_url=https://github.com/espressif/esp-adf.git
adf_commit=d0493218b6986e5663a5465b6e2545a336ef901d # тег v2.8
adf=${ADF_DIR:-/tmp/esp-adf}

if [ ! -d "$adf/.git" ]; then
  git init -q "$adf"
  git -C "$adf" remote add origin "$adf_url"
  git -C "$adf" fetch -q --depth 1 origin "$adf_commit"
  git -C "$adf" checkout -q FETCH_HEAD
  # ESP-IDF берётся из образа, поэтому его подмодуль внутри ESP-ADF не нужен.
  git -C "$adf" submodule update -q --init --depth 1 components/esp-adf-libs components/esp-sr
fi
actual=$(git -C "$adf" rev-parse HEAD)
if [ "$actual" != "$adf_commit" ]; then
  echo "ESP-ADF в $adf на коммите $actual, а закреплён $adf_commit (v2.8)" >&2
  exit 1
fi

export ADF_PATH="$adf"
# Скрипты окружения Espressif не рассчитаны на set -u. ESP-ADF накладывает свои правки на ESP-IDF.
set +u
# shellcheck disable=SC1091
. "$ADF_PATH/export.sh" >/dev/null
set -u

# Копия dependencies.lock до сборки: сборка сверяется с ней без git, которому в контейнере CI папка
# репозитория чужая (её владелец не root).
log=$(mktemp)
lock=$(mktemp)
fake_settings=$(mktemp)
trap 'rm -f "$log" "$lock" "$fake_settings"' EXIT
cp dependencies.lock "$lock"
# Настоящих настроек устройства в CI нет и быть не должно: сборка идёт с выдуманными. На Mac так же,
# чтобы проверка не зависела от ~/.config; следующая обычная сборка вернёт настоящие.
python scripts/settings.py fake --out "$fake_settings"
DEVICE_SETTINGS="$fake_settings" idf.py build 2>&1 | tee "$log"

# Предупреждения компилятора в нашем коде (main и свои компоненты), а не в чужих компонентах.
warnings=$(grep -E ':[0-9]+:[0-9]+: warning:' "$log" | grep -F -e "$PWD/main/" -e "$PWD/components/" || true)
if [ -n "$warnings" ]; then
  echo "Предупреждения компилятора в нашем коде:" >&2
  echo "$warnings" >&2
  exit 1
fi

if ! diff -u "$lock" dependencies.lock; then
  echo "Сборка поменяла dependencies.lock: версии компонентов реестра должны оставаться закреплёнными" >&2
  exit 1
fi
echo "Сборка прошла: ESP-ADF $adf_commit, предупреждений в нашем коде нет, dependencies.lock не менялся"
