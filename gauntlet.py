#!/usr/bin/env python3
"""
Гонка между PrikolEngine и Stockfish (с UCI_LimitStrength).
Игры играются на разных стартовых позициях, чередуем стороны.
В конце — счёт + грубая оценка Эло по формуле логистической регрессии.

Использование:
    .venv/bin/python gauntlet.py [SF_ELO] [GAMES] [MOVETIME_MS]

Пример:
    .venv/bin/python gauntlet.py 2200 20 500
"""
import sys, math, os, time, random
from pathlib import Path
import chess
import chess.engine
from match_state import MatchState

ROOT = Path(__file__).parent
# 5-й аргумент — путь к тестируемому движку. По умолчанию engine_bin (0.2).
# Относительные пути резолвятся от папки скрипта.
def _resolve_engine(p):
    pp = Path(p)
    return pp if pp.is_absolute() else (ROOT / pp).resolve()
ENGINE = _resolve_engine(sys.argv[5]) if len(sys.argv) > 5 else ROOT / "engine_bin"

SF_ARG = sys.argv[1] if len(sys.argv) > 1 else "2200"
# Формат: "2200" → UCI_Elo=2200, "skill15" → Skill Level=15 (стабильнее, не крашит)
USE_SKILL = SF_ARG.startswith("skill")
SF_LEVEL = int(SF_ARG.replace("skill", ""))
SKILL_ELO = {0:1350, 1:1450, 2:1550, 3:1650, 4:1750, 5:1850, 6:1950, 7:2050,
             8:2150, 9:2200, 10:2250, 11:2350, 12:2450, 13:2550, 14:2650,
             15:2750, 16:2850, 17:2950, 18:3050, 19:3150, 20:3250}
SF_ELO = SKILL_ELO.get(SF_LEVEL, 2000) if USE_SKILL else SF_LEVEL
GAMES = int(sys.argv[2]) if len(sys.argv) > 2 else 20
# Третий аргумент — movetime для нашего движка.
PRIKOL_MS = int(sys.argv[3]) if len(sys.argv) > 3 else 500
# Четвёртый — для Stockfish; если не задан, такой же как у нас.
SF_MS = int(sys.argv[4]) if len(sys.argv) > 4 else PRIKOL_MS

# Несколько стандартных стартовых позиций (для разнообразия).
OPENINGS = [
    chess.STARTING_FEN,
    "rnbqkb1r/pppppppp/5n2/8/8/2N5/PPPPPPPP/R1BQKBNR w KQkq - 2 2",
    "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/8/PPPP1PPP/RNBQKBNR w KQkq c6 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2",
    "rnbqkb1r/pppppppp/5n2/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 1 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/5N2/PPPP1PPP/RNBQKBNR b KQkq - 1 2",
]

def play_game(white, black, white_ms, black_ms, start_fen, state=None):
    """Returns (result, faulty_side, err)."""
    board = chess.Board(start_fen)
    while not board.is_game_over(claim_draw=True):
        is_white_turn = board.turn == chess.WHITE
        engine = white if is_white_turn else black
        mt = white_ms if is_white_turn else black_ms
        try:
            res = engine.play(board, chess.engine.Limit(time=mt / 1000))
        except (chess.engine.EngineError, chess.engine.EngineTerminatedError, BrokenPipeError) as e:
            faulty = 'w' if board.turn == chess.WHITE else 'b'
            return (None, faulty, str(e))
        if res.move is None:
            break
        board.push(res.move)
        if state is not None:
            state.push_move(board, res.move)
    return (board.result(claim_draw=True), None, None)

def expected(rating_a, rating_b):
    return 1 / (1 + 10 ** ((rating_b - rating_a) / 400))

def estimate_elo(opp_elo, wins, draws, losses):
    n = wins + draws + losses
    if n == 0: return None
    score = (wins + 0.5 * draws) / n
    # ограничим, чтобы избежать log(0)
    score = max(0.001, min(0.999, score))
    diff = -400 * math.log10(1 / score - 1)
    return opp_elo + diff

def main():
    if not ENGINE.exists():
        print("Сначала: make")
        sys.exit(1)

    if PRIKOL_MS == SF_MS:
        tc_str = f"movetime={PRIKOL_MS}ms"
    else:
        tc_str = f"Prikol={PRIKOL_MS}ms  Stockfish={SF_MS}ms"
    sf_label = "FULL" if (SF_ELO == 0 and not USE_SKILL) else str(SF_ELO)
    print(f"Prikol vs Stockfish(Elo={sf_label}), {GAMES} игр, {tc_str}")

    state = MatchState("Prikol", f"SF@{sf_label}", "PrikolEngine", f"Stockfish (Elo={sf_label})")
    print("-" * 60)

    def open_sf():
        eng = chess.engine.SimpleEngine.popen_uci("stockfish")
        if USE_SKILL:
            eng.configure({"Skill Level": SF_LEVEL})
        elif SF_ELO == 0:
            # Полная сила: никакого ослабления, только тайм-гандикап через SF_MS.
            # UCI_LimitStrength оставляем False (дефолт).
            pass
        else:
            eng.configure({"UCI_LimitStrength": True, "UCI_Elo": SF_ELO})
        return eng

    def open_prikol():
        return chess.engine.SimpleEngine.popen_uci(str(ENGINE))

    wins = draws = losses = sf_crashes = 0
    t0 = time.time()
    for i in range(GAMES):
        opening = OPENINGS[i % len(OPENINGS)]
        prikol_white = (i % 2 == 0)
        # Свежие движки на каждую партию — изолируем падения SF.
        try:
            prikol = open_prikol()
        except Exception as e:
            print(f"  PrikolEngine не стартовал: {e}"); break
        try:
            sf = open_sf()
        except Exception as e:
            print(f"  Stockfish не стартовал: {e}"); prikol.quit(); break

        if prikol_white:
            white, black = prikol, sf
            white_ms, black_ms = PRIKOL_MS, SF_MS
        else:
            white, black = sf, prikol
            white_ms, black_ms = SF_MS, PRIKOL_MS
        state.start_game(i + 1, GAMES, prikol_white, PRIKOL_MS, SF_MS, opening)
        result, faulty, err = play_game(white, black, white_ms, black_ms, opening, state)

        try: prikol.quit()
        except Exception: pass
        try: sf.quit()
        except Exception: pass

        if result is None:
            crashed_engine = white if faulty == 'w' else black
            if crashed_engine is sf or err and "process died" in err:
                sf_crashes += 1
                print(f"  [{i+1:3d}/{GAMES}] SF CRASH (не засчитано): {err[:80] if err else ''}")
                continue
            else:
                if (faulty == 'w' and prikol_white) or (faulty == 'b' and not prikol_white):
                    losses += 1
                    result_str = "PRIKOL CRASH"
                else:
                    wins += 1
                    result_str = "SF CRASH?"
        else:
            if result == "1-0":
                if prikol_white: wins += 1
                else: losses += 1
            elif result == "0-1":
                if prikol_white: losses += 1
                else: wins += 1
            else:
                draws += 1
            result_str = result + (" (W)" if prikol_white else " (B)")

        state.update_score(wins, draws, losses)
        if result is not None:
            state.finish_game(i + 1, prikol_white, result, i + 1 == GAMES)

        est = estimate_elo(SF_ELO, wins, draws, losses)
        elapsed = time.time() - t0
        est_str = f"{est:.0f}" if est is not None else "—"
        print(f"  [{i+1:3d}/{GAMES}] {result_str:14s} | "
              f"+{wins} ={draws} -{losses} | "
              f"Эло≈{est_str} | {elapsed:.0f}s")

    if sf_crashes:
        print(f"  Stockfish крашнулся {sf_crashes} раз(а) — эти партии не учитывались.")

    print("-" * 60)
    n = wins + draws + losses
    score = (wins + 0.5 * draws) / max(n, 1)
    print(f"Итог: +{wins} ={draws} -{losses}  ({score*100:.1f}%)")
    if SF_ELO == 0 and not USE_SKILL:
        # Полная сила SF с тайм-гандикапом — абсолютная калибровка невозможна
        # без знания эффективного Эло SF на данном movetime. Печатаем счёт и
        # дельту относительно 50%, чтобы можно было сравнивать движки между
        # собой по этому же бенчмарку.
        diff = -400 * math.log10(1 / max(0.001, min(0.999, score)) - 1)
        print(f"Дельта Эло (Prikol − SF_full@{SF_MS}ms): {diff:+.0f}  "
              f"(полная сила SF, тайм-гандикап)")
    else:
        est = estimate_elo(SF_ELO, wins, draws, losses)
        if est is None:
            print(f"Оценочный Эло Prikol ≈ — (нет партий)")
        else:
            print(f"Оценочный Эло Prikol ≈ {est:.0f}  "
                  f"(против SF@{SF_ELO})")

if __name__ == "__main__":
    main()
