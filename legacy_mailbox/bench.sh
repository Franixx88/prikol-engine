#!/usr/bin/env bash
# Гоняет PrikolEngine против Stockfish, ограниченного по Эло, чтобы прикинуть силу.
# Stockfish с UCI_LimitStrength + UCI_Elo даёт грубую оценку (не идеальную, но рабочую).
set -e
cd "$(dirname "$0")"

ENGINE="$PWD/engine_bin"
[ -x "$ENGINE" ] || { echo "Сначала: make"; exit 1; }
command -v stockfish >/dev/null || { echo "Поставь stockfish: sudo pacman -S stockfish"; exit 1; }
command -v cutechess-cli >/dev/null || { echo "Поставь cutechess: sudo pacman -S cutechess"; exit 1; }

# Какой уровень Stockfish бить
SF_ELO="${1:-2200}"
GAMES="${2:-20}"
TC="${3:-10+0.1}"

echo "=== PrikolEngine vs Stockfish (UCI_Elo=$SF_ELO), $GAMES игр, TC=$TC ==="

cutechess-cli \
    -engine name=Prikol cmd="$ENGINE" proto=uci \
    -engine name=SF_$SF_ELO cmd=stockfish proto=uci \
        option.UCI_LimitStrength=true option.UCI_Elo=$SF_ELO \
    -each tc=$TC \
    -rounds $((GAMES/2)) -games 2 -repeat \
    -concurrency 2 \
    -pgnout games.pgn \
    -ratinginterval 2
