#!/bin/sh
# Самопроверка поиска секретов (scripts/check-secrets.sh) на временных репозиториях с подставным ключом устройства.
# Ключ собирается при запуске из двух половин, поэтому в файлах репозитория его нет, а тестовые коммиты живут
# только во временной папке. Работает в образе gitleaks, так её запускает каждый PR (.github/workflows/checks.yml):
#   docker run --rm -v "$PWD:/repo:ro" -w /repo --entrypoint sh <образ из checks.yml> tests/secrets/test_check_secrets.sh
set -u
check="$(cd "$(dirname "$0")/../.." && pwd)/scripts/check-secrets.sh"
half1=Zq8vR2mX7tLp4
half2=Wn9sKc3Hd6Yb1Fj5Ge0
failed=0

fail() {
  echo "Не прошло: $1"
  failed=1
}

new_repo() {
  cd "$(mktemp -d)" || exit 1
  git init -q -b main .
  git config user.email test@example.org
  git config user.name "Тест"
  echo "# Пример" > README.md
  git add README.md
  git commit -qm "Начало"
}

# Ключ устройства строкой настроек, как если бы файл настроек сборки попал в коммит.
stage_key() {
  printf 'DEVICE_KEY=%s%s\n' "$half1" "$half2" > settings.env
  git add -f settings.env
}

# Поиск по коммитам base..HEAD должен найти ключ: код выхода не 0 мог дать и сбой, поэтому
# в отчёте должен быть файл с ключом, а самого ключа быть не должно.
expect_key_found() {
  report=$(sh "$check" "$base..HEAD" 2>&1) && fail "$1: ключ не найден"
  echo "$report" | grep -q "File: *settings.env" || fail "$1: в отчёте нет файла с ключом"
  echo "$report" | grep -q "$half1$half2" && fail "$1: ключ попал в отчёт"
}

new_repo
base=$(git rev-parse HEAD)
stage_key
git commit -qm "Настройки"
expect_key_found "ключ в коммите диапазона"

# В истории ключ остаётся, даже если следующий коммит его убрал.
new_repo
base=$(git rev-parse HEAD)
stage_key
git commit -qm "Настройки"
git rm -q settings.env
git commit -qm "Убраны настройки"
expect_key_found "ключ, убранный следующим коммитом"

# Ключ вписан в коммит слияния, например когда в ветку вливают main.
new_repo
base=$(git rev-parse HEAD)
git checkout -qb feature
echo "Правка" > feature.md
git add feature.md
git commit -qm "Правка в ветке"
git checkout -q main
echo "Правка" >> README.md
git commit -qam "Правка в main"
git checkout -q feature
git merge -q --no-commit main >/dev/null 2>&1
stage_key
git commit -qm "Слияние с main"
expect_key_found "ключ, вписанный при слиянии"

# Проверяются только коммиты диапазона: ключ из более ранней истории не мешает чистому PR.
new_repo
stage_key
git commit -qm "Настройки"
base=$(git rev-parse HEAD)
echo "Правка" >> README.md
git commit -qam "Правка"
sh "$check" "$base..HEAD" >/dev/null 2>&1 || fail "чистый диапазон не прошёл"

[ "$failed" -eq 0 ] && echo "Поиск секретов: подставной ключ находится, чистый диапазон проходит."
exit "$failed"
