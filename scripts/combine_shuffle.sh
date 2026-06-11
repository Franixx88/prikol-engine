#!/bin/bash
# «Петля самокритики», шаг 2: смешивание базы с намайненными позициями.
#
# OUT = BASE + WEIGHT копий MINED, перемешано бакет-шаффлом (без загрузки
# всего в RAM, в отличие от shuf). Бакетов столько, чтобы каждый 4M-блок
# чанкового тренера получил равномерную пропорцию base/mined; внутри блока
# тренер шаффлит сам.
#
# Использование: combine_shuffle.sh BASE.epd MINED.epd OUT.epd [WEIGHT] [BUCKETS]
set -euo pipefail

BASE=$1; MINED=$2; OUT=$3
WEIGHT=${4:-4}
BUCKETS=${5:-64}
BKT_DIR=$(dirname "$OUT")/.shuffle_bkt
rm -rf "$BKT_DIR"; mkdir -p "$BKT_DIR"

echo "База: $(wc -l < "$BASE") строк; mined: $(wc -l < "$MINED") × $WEIGHT"

# Раскидываем строки по бакетам случайно (один проход, O(disk)).
{ cat "$BASE"; for i in $(seq "$WEIGHT"); do cat "$MINED"; done; } | \
  awk -v n="$BUCKETS" -v dir="$BKT_DIR" 'BEGIN{srand(42)} {print > (dir "/b" int(rand()*n))}'

cat "$BKT_DIR"/b* > "$OUT"
rm -rf "$BKT_DIR"
echo "Готово: $(wc -l < "$OUT") строк → $OUT"
