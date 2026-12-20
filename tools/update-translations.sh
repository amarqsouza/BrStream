#!/usr/bin/env bash
# Atualiza todas as traduções (locales/brstream_*.ts) a partir do código: frases
# novas entram sem tradução ("unfinished"), as que saíram somem. O pt-BR é
# preenchido pelo script Python, que lista o que faltar; os demais idiomas
# ficam com as frases novas em inglês até alguém traduzir.
set -euo pipefail
root="$(dirname "$(dirname "$(readlink -f "$0")")")"
lupdate=/usr/lib/qt6/bin/lupdate
"$lupdate" -silent -locations none -no-obsolete "$root/src" -ts "$root/locales/brstream_template.ts"
"$lupdate" -silent -locations none -no-obsolete -target-language pt_BR "$root/src" -ts "$root/locales/brstream_pt_BR.ts"
for ts in "$root"/locales/brstream_*.ts; do
  code="$(basename "$ts" .ts)"
  code="${code#brstream_}"
  case "$code" in template|pt_BR) continue ;; esac
  "$lupdate" -silent -locations none -no-obsolete -target-language "$code" "$root/src" -ts "$ts"
done
python3 "$root/tools/i18n/mark_review.py" "$root"
python3 "$root/tools/translations_pt_BR.py" "$root/locales/brstream_pt_BR.ts"
