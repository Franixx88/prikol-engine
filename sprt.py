#!/usr/bin/env python3
"""SPRT-харнесс: последовательный тест отношения правдоподобия для движков.

Зачем он нужен (урок цикла-1): фиксированный матч на N партий НЕ разрешает
мелкие приросты — ±12 Эло на 60 партиях утонули в CI −78…+102. SPRT же играет
ровно столько партий, сколько нужно, чтобы СТАТИСТИЧЕСКИ принять одну из двух
гипотез, и останавливается рано на явных исходах.

Использование:
    .venv/bin/python sprt.py <candidate_bin> <baseline_bin> [opts]
    --elo0 0 --elo1 5      две гипотезы (H0: прироста нет; H1: +5 Эло)
    --alpha 0.05 --beta 0.05   ошибки I/II рода
    --movetime 300         мс на ход
    --maxpairs 5000        потолок пар партий (страховка)
    --pgn sprt.pgn

Математика (пентаномиальная GSPRT, как на Fishtest/OpenBench):
  • Играем ПАРАМИ: один и тот же дебют, цвета меняются местами. Это убирает
    дисперсию от «повезло с цветом/дебютом» — пара даёт счёт в {0,.5,1,1.5,2}
    для кандидата. Пентаномиальная модель (5 исходов пары) сходится быстрее
    триномиальной (3 исхода партии).
  • Гипотезы заданы в Эло; переводим в ожидаемый счёт логистикой
    p(elo) = 1/(1+10^(-elo/400)). Ожидаемый счёт ПАРЫ = 2·p.
  • LLR (нормальное приближение GSPRT, оценка дисперсии из данных):
        LLR = (μ1−μ0)·(2·μ̂ − μ0 − μ1) / (2·Var[μ̂])
    где μ̂ — средний счёт пары, μ0/μ1 — ожидаемые счёта пары под H0/H1.
  • Границы Вальда: принять H1 при LLR ≥ log((1−β)/α);
                    принять H0 при LLR ≤ log(β/(1−α)).
"""
import sys, time, math, argparse
from pathlib import Path
import chess
import chess.engine

ROOT = Path(__file__).parent

# Дебютный набор (тот же, что в ab_match.py — сбалансированные старты).
OPENINGS = [
    chess.STARTING_FEN,
    "rnbqkb1r/pppppppp/5n2/8/8/2N5/PPPPPPPP/R1BQKBNR w KQkq - 2 2",
    "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/8/PPPP1PPP/RNBQKBNR w KQkq c6 0 2",
    "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2",
    "rnbqkb1r/pppppppp/5n2/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 1 2",
    "rnbqkbnr/pp1ppppp/8/2p5/4P3/5N2/PPPP1PPP/RNBQKBNR b KQkq - 1 2",
    "rnbqkbnr/pppp1ppp/8/4p3/2P5/8/PP1PPPPP/RNBQKBNR b KQkq c3 0 2",
    "rnbqkbnr/pppppp1p/6p1/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 0 2",
    "rnbqkbnr/pp1ppppp/2p5/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 0 2",
]


def _resolve(p):
    pp = Path(p)
    return pp if pp.is_absolute() else (ROOT / pp).resolve()


def elo_to_score(elo):
    """Логистическая модель: ожидаемый счёт одной партии при перевесе elo."""
    return 1.0 / (1.0 + 10.0 ** (-elo / 400.0))


def play_game(white, black, fen, mt):
    """Одна партия. Возвращает счёт БЕЛЫХ в {1.0, 0.5, 0.0} и финальную доску."""
    b = chess.Board(fen)
    while not b.is_game_over(claim_draw=True) and len(b.move_stack) < 300:
        eng = white if b.turn == chess.WHITE else black
        try:
            r = eng.play(b, chess.engine.Limit(time=mt / 1000))
        except Exception:
            # Движок упал/завис на этом ходу — присуждаем поражение стороне хода.
            return (0.0 if b.turn == chess.WHITE else 1.0), b
        if r.move is None:
            break
        b.push(r.move)
    res = b.result(claim_draw=True)
    return ({"1-0": 1.0, "0-1": 0.0}.get(res, 0.5)), b


def save_pgn(path, board, white_name, black_name, result_str, opening_fen, rnd):
    import chess.pgn
    game = chess.pgn.Game.from_board(board)
    game.headers["Event"] = "sprt"
    game.headers["Round"] = str(rnd)
    game.headers["White"] = white_name
    game.headers["Black"] = black_name
    game.headers["Result"] = result_str
    if opening_fen != chess.STARTING_FEN:
        game.headers["FEN"] = opening_fen
        game.headers["SetUp"] = "1"
    with open(path, "a") as f:
        f.write(str(game) + "\n\n")


def pentanomial_llr(counts, elo0, elo1):
    """LLR по пентаномиальным счётчикам пар. counts[k] = число пар со счётом
    кандидата k·0.5 (k=0..4 → 0,0.5,1,1.5,2). Возвращает (LLR, N_пар, μ̂_за_партию).

    Нормальное приближение GSPRT: моделируем средний счёт пары нормальным с
    дисперсией, оценённой из выборки. LLR двух простых гипотез о среднем при
    известной (оценённой) дисперсии = (μ1−μ0)(2μ̂−μ0−μ1)/(2 Var[μ̂])."""
    N = sum(counts)
    if N == 0:
        return 0.0, 0, 0.5
    scores = [0.0, 0.5, 1.0, 1.5, 2.0]          # счёт пары (units [0,2])
    mu = sum(c * s for c, s in zip(counts, scores)) / N      # среднее пары
    m2 = sum(c * s * s for c, s in zip(counts, scores)) / N  # второй момент
    var = m2 - mu * mu                           # дисперсия счёта пары
    var_mean = var / N                           # дисперсия среднего
    if var_mean <= 1e-12:
        # Вырожденный случай (все пары одинаковы) — нет информации о разбросе.
        return 0.0, N, mu / 2.0
    mu0 = 2.0 * elo_to_score(elo0)               # ожид. счёт пары под H0
    mu1 = 2.0 * elo_to_score(elo1)               # ... под H1
    llr = (mu1 - mu0) * (2.0 * mu - mu0 - mu1) / (2.0 * var_mean)
    return llr, N, mu / 2.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("candidate")
    ap.add_argument("baseline")
    ap.add_argument("--elo0", type=float, default=0.0)
    ap.add_argument("--elo1", type=float, default=5.0)
    ap.add_argument("--alpha", type=float, default=0.05)
    ap.add_argument("--beta", type=float, default=0.05)
    ap.add_argument("--movetime", type=int, default=300)
    ap.add_argument("--maxpairs", type=int, default=5000)
    ap.add_argument("--pgn", default="sprt.pgn")
    a = ap.parse_args()

    CAND, BASE = _resolve(a.candidate), _resolve(a.baseline)
    PGN = _resolve(a.pgn)
    open(PGN, "w").close()

    # Границы Вальда.
    A = math.log(a.beta / (1.0 - a.alpha))        # ≤ A → принять H0
    B = math.log((1.0 - a.beta) / a.alpha)        # ≥ B → принять H1

    print(f"SPRT  cand={CAND.name}  base={BASE.name}")
    print(f"H0: +{a.elo0:.1f} Эло   H1: +{a.elo1:.1f} Эло   "
          f"α={a.alpha} β={a.beta}   {a.movetime}мс/ход")
    print(f"Границы LLR: [{A:+.3f}, {B:+.3f}]  (пентаномиально, пары партий)")
    print("-" * 64)

    counts = [0, 0, 0, 0, 0]   # пентаномиальные счётчики пар
    W = D = L = 0              # триномиальная сводка (для читаемости вывода)
    t0 = time.time()
    verdict = None

    for pair in range(a.maxpairs):
        fen = OPENINGS[pair % len(OPENINGS)]
        # Поднимаем движки заново на каждую пару (свежие TT/история — детерминизм).
        try:
            cand = chess.engine.SimpleEngine.popen_uci(str(CAND))
            base = chess.engine.SimpleEngine.popen_uci(str(BASE))
        except Exception as e:
            print(f"Не стартовал движок: {e}"); break

        pair_score = 0.0   # счёт КАНДИДАТА за пару, в [0,2]
        for game_in_pair in range(2):
            cand_white = (game_in_pair == 0)   # игра 1: кандидат бел; игра 2: чёрн
            w, b = (cand, base) if cand_white else (base, cand)
            ws, board = play_game(w, b, fen, a.movetime)   # счёт белых
            cand_score = ws if cand_white else (1.0 - ws)  # → счёт кандидата
            pair_score += cand_score
            if cand_score == 1.0: W += 1
            elif cand_score == 0.0: L += 1
            else: D += 1
            res_str = "1-0" if ws == 1.0 else ("0-1" if ws == 0.0 else "1/2-1/2")
            wn = CAND.name if cand_white else BASE.name
            bn = BASE.name if cand_white else CAND.name
            save_pgn(PGN, board, str(wn), str(bn), res_str, fen, pair * 2 + game_in_pair + 1)

        counts[int(round(pair_score * 2))] += 1
        llr, npairs, score_rate = pentanomial_llr(counts, a.elo0, a.elo1)
        elo_est = -400 * math.log10(1 / max(0.001, min(0.999, score_rate)) - 1)
        el = time.time() - t0
        print(f"  пара {pair+1:4d} | LLR {llr:+.3f} | "
              f"+{W} ={D} -{L} | ~{elo_est:+.0f} Эло | {el:.0f}s")

        if llr >= B:
            verdict = f"H1 ПРИНЯТА — кандидат сильнее (+{a.elo1:.0f} Эло правдоподобнее)"; break
        if llr <= A:
            verdict = f"H0 ПРИНЯТА — прироста нет (+{a.elo0:.0f} Эло правдоподобнее)"; break

        try: cand.quit()
        except: pass
        try: base.quit()
        except: pass

    print("-" * 64)
    n = W + D + L
    score = (W + 0.5 * D) / n if n else 0.5
    elo_est = -400 * math.log10(1 / max(0.001, min(0.999, score)) - 1)
    print(f"Итог: +{W} ={D} -{L}  ({score*100:.1f}%)  ~{elo_est:+.0f} Эло  "
          f"LLR={llr:+.3f}")
    print("ВЕРДИКТ: " + (verdict or "не сошлось в пределах --maxpairs (нужно больше партий)"))


if __name__ == "__main__":
    main()
