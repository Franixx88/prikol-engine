"""Общий модуль live-состояния матча для ab_match.py и gauntlet.py."""
import json
from pathlib import Path
import chess

ROOT = Path(__file__).parent
STATE_PATH = ROOT / "web" / "match_state.json"


class MatchState:
    def __init__(self, us_short, opp_short, us_name=None, opp_name=None):
        self.s = {
            "us_short": us_short,
            "opp_short": opp_short,
            "us_name": us_name or us_short,
            "opp_name": opp_name or opp_short,
            "us_movetime_ms": 0,
            "opp_movetime_ms": 0,
            "game_idx": 0,
            "games_total": 0,
            "us_white": True,
            "us_wins": 0, "us_draws": 0, "us_losses": 0,
            "fen": chess.STARTING_FEN,
            "last_move": "",
            "moves": [],
            "history": [],
            "status": "playing",
        }

    def save(self):
        try:
            STATE_PATH.write_text(json.dumps(self.s))
        except Exception:
            pass

    def start_game(self, idx, total, us_white, us_ms, opp_ms, fen):
        self.s["game_idx"] = idx
        self.s["games_total"] = total
        self.s["us_white"] = us_white
        self.s["us_movetime_ms"] = us_ms
        self.s["opp_movetime_ms"] = opp_ms
        self.s["fen"] = fen
        self.s["last_move"] = ""
        self.s["moves"] = []
        self.save()

    def push_move(self, board, move):
        self.s["last_move"] = move.uci()
        self.s["fen"] = board.fen()
        self.s["moves"].append(move.uci())
        self.save()

    def finish_game(self, idx, us_white, result, is_last):
        self.s["history"].append(
            {"game": idx, "us_white": us_white, "result": result}
        )
        if is_last:
            self.s["status"] = "finished"
        self.save()

    def update_score(self, wins, draws, losses):
        self.s["us_wins"] = wins
        self.s["us_draws"] = draws
        self.s["us_losses"] = losses
        self.save()
