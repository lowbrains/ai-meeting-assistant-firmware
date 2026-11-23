#!/bin/sh
# Поиск секретов (gitleaks) в коммитах диапазона: ключ, добавленный и убранный внутри диапазона, тоже находится.
# Коммит слияния проверяется по тому, что он приносит в ветку: без этого git log его изменений не показывает.
# Найденный ключ в отчёт не печатается. Работает в образе gitleaks, из корня репозитория:
#   docker run --rm -v "$PWD:/repo:ro" -w /repo --entrypoint sh <образ из .github/workflows/checks.yml> \
#     scripts/check-secrets.sh main..HEAD
# Так же каждый PR проверяет .github/workflows/checks.yml.
set -eu
range=${1:?"Нужен диапазон коммитов, например main..HEAD"}
exec gitleaks git --log-opts="--diff-merges=first-parent $range" --redact --verbose --no-banner --no-color .
