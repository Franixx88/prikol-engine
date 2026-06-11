#!/bin/bash
# Полный свип тренировок на 2.4М позиций (dataset_scored_40k.epd).
# Запускать на сервере. Логи каждой тренировки сохраняются отдельно.
#
# Использование: bash scripts/train_sweep_40k.sh
#
# Финальные .h файлы появятся в engine-next/ как:
#   nnue_weights_40k_h256_L08.h
#   nnue_weights_40k_h256_L10.h
#   nnue_weights_40k_h512_L08.h
#   nnue_weights_40k_h768_L08.h
#   nnue_weights_40k_h1024_L08.h

set -e
cd "$(dirname "$0")/.."

DATA=dataset_scored_40k.epd
EPOCHS=50
BATCH=16384   # на 4090 хватит, больше batch = быстрее эпохи

if [[ ! -f "$DATA" ]]; then
    echo "ERROR: $DATA не найден"
    exit 1
fi

echo "=== Свип тренировок на $(wc -l < $DATA) позициях, $EPOCHS эпох, batch=$BATCH ==="
echo

run_train () {
    local hidden=$1
    local lambda=$2
    local tag=$3
    local outweights="engine-next/nnue_weights_40k_h${hidden}_L${tag}.h"
    local logfile="train_40k_h${hidden}_L${tag}.log"
    echo "--- HIDDEN=$hidden LAMBDA=$lambda → $outweights ---"
    NNUE_LAMBDA=$lambda python3 scripts/train_nnue.py "$DATA" $EPOCHS $BATCH $hidden "$outweights" \
        2>&1 | tee "$logfile" | grep -E "Epoch  (10|20|30|40|50)|Лучший|Готово"
    echo
}

run_train 256  0.8 08
run_train 256  1.0 10
run_train 512  0.8 08
run_train 768  0.8 08
run_train 1024 0.8 08

echo "=== ВСЕ ТРЕНИРОВКИ ЗАВЕРШЕНЫ ==="
ls -la engine-next/nnue_weights_40k_*.h
echo
echo "Сводка val_loss:"
grep "Лучший val_loss" train_40k_*.log
