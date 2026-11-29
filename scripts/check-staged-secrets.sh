#!/bin/sh
# Поиск секретов (gitleaks) в том, что уходит в коммит; зовут хуки pre-commit и pre-merge-commit.
# Нет gitleaks, значит коммит останавливается, а не проходит без проверки. Найденное в отчёт не печатается.
# На Mac: brew install gitleaks. Коммиты PR целиком проверяет CI (scripts/check-secrets.sh).
if ! command -v gitleaks >/dev/null 2>&1; then
  echo "Нет gitleaks: поиск секретов не запустить, коммит остановлен. Установить: brew install gitleaks" >&2
  exit 1
fi
exec gitleaks git --pre-commit --staged --redact --no-banner --no-color .
