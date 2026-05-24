#!/usr/bin/env python3
"""Собирает polyglot-книгу из вручную прописанных дебютных линий.

Вывод: book.bin в корне проекта.
Запуск:
    .venv/bin/python scripts/build_book.py
"""
import struct
from pathlib import Path
import chess
import chess.polyglot

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "book.bin"

# Дебютные линии в UCI-нотации. Можно сколько угодно добавлять.
OPENINGS = [
    # === e4 ===
    # Italian Game / Giuoco Piano
    "e2e4 e7e5 g1f3 b8c6 f1c4 f8c5 c2c3 g8f6 d2d3 d7d6",
    "e2e4 e7e5 g1f3 b8c6 f1c4 f8c5 c2c3 g8f6 d2d3 a7a6 e1g1 b7b5 c4b3 d7d6",
    "e2e4 e7e5 g1f3 b8c6 f1c4 g8f6 d2d3 f8c5 e1g1",
    # Ruy Lopez (Spanish)
    "e2e4 e7e5 g1f3 b8c6 f1b5 a7a6 b5a4 g8f6 e1g1 f8e7 f1e1 b7b5 a4b3 d7d6 c2c3 e8g8 h2h3",
    "e2e4 e7e5 g1f3 b8c6 f1b5 a7a6 b5a4 g8f6 e1g1 b7b5 a4b3 f8e7 f1e1 d7d6 c2c3 e8g8",
    "e2e4 e7e5 g1f3 b8c6 f1b5 g8f6 e1g1 f6e4 f1e1 e4d6",
    # Scotch
    "e2e4 e7e5 g1f3 b8c6 d2d4 e5d4 f3d4 g8f6 d4c6 b7c6 e4e5",
    "e2e4 e7e5 g1f3 b8c6 d2d4 e5d4 f3d4 f8c5 c1e3 d8f6",
    # Petroff
    "e2e4 e7e5 g1f3 g8f6 f3e5 d7d6 e5f3 f6e4 d2d4 d6d5 f1d3",
    # Vienna
    "e2e4 e7e5 b1c3 g8f6 f2f4 d7d5 f4e5 f6e4",
    # Sicilian Najdorf
    "e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 a7a6 c1e3 e7e5 d4b3",
    "e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 a7a6 f1e2 e7e5 d4b3",
    # Sicilian Sveshnikov
    "e2e4 c7c5 g1f3 b8c6 d2d4 c5d4 f3d4 g8f6 b1c3 e7e5 d4b5 d7d6 c1g5",
    # Sicilian Dragon
    "e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 g7g6 c1e3 f8g7 f2f3 b8c6",
    # Sicilian Taimanov
    "e2e4 c7c5 g1f3 e7e6 d2d4 c5d4 f3d4 b8c6 b1c3 d8c7",
    # Caro-Kann classical
    "e2e4 c7c6 d2d4 d7d5 b1c3 d5e4 c3e4 c8f5 e4g3 f5g6 h2h4 h7h6 g1f3 b8d7",
    # Caro-Kann advance
    "e2e4 c7c6 d2d4 d7d5 e4e5 c8f5 h2h4 h7h5 c2c4",
    # French Winawer
    "e2e4 e7e6 d2d4 d7d5 b1c3 f8b4 e4e5 c7c5 a2a3 b4c3 b2c3 g8e7",
    # French Tarrasch
    "e2e4 e7e6 d2d4 d7d5 b1d2 g8f6 e4e5 f6d7 f1d3",
    # Scandinavian
    "e2e4 d7d5 e4d5 d8d5 b1c3 d5a5 d2d4 g8f6",
    "e2e4 d7d5 e4d5 g8f6 d2d4 f6d5",
    # Pirc / Modern
    "e2e4 d7d6 d2d4 g8f6 b1c3 g7g6 g1f3 f8g7 f1e2 e8g8",
    "e2e4 g7g6 d2d4 f8g7 b1c3 d7d6 g1f3",
    # Alekhine
    "e2e4 g8f6 e4e5 f6d5 d2d4 d7d6 g1f3 d5b6",

    # === d4 ===
    # Queen's Gambit declined
    "d2d4 d7d5 c2c4 e7e6 b1c3 g8f6 c1g5 f8e7 e2e3 e8g8 g1f3 h7h6",
    "d2d4 d7d5 c2c4 e7e6 b1c3 g8f6 g1f3 f8e7 c1f4 e8g8",
    # Slav
    "d2d4 d7d5 c2c4 c7c6 g1f3 g8f6 b1c3 d5c4 a2a4 c8f5",
    # Queen's Gambit accepted
    "d2d4 d7d5 c2c4 d5c4 g1f3 g8f6 e2e3 e7e6 f1c4",
    # King's Indian
    "d2d4 g8f6 c2c4 g7g6 b1c3 f8g7 e2e4 d7d6 g1f3 e8g8 f1e2 e7e5 e1g1 b8c6 d4d5 c6e7",
    "d2d4 g8f6 c2c4 g7g6 b1c3 f8g7 e2e4 d7d6 f2f3 e8g8 c1e3",
    # Grünfeld
    "d2d4 g8f6 c2c4 g7g6 b1c3 d7d5 c4d5 f6d5 e2e4 d5c3 b2c3 f8g7",
    # Nimzo-Indian
    "d2d4 g8f6 c2c4 e7e6 b1c3 f8b4 e2e3 e8g8 f1d3 d7d5",
    "d2d4 g8f6 c2c4 e7e6 b1c3 f8b4 d1c2 e8g8",
    # Queen's Indian
    "d2d4 g8f6 c2c4 e7e6 g1f3 b7b6 g2g3 c8b7 f1g2",
    # Bogo-Indian
    "d2d4 g8f6 c2c4 e7e6 g1f3 f8b4 c1d2",
    # Catalan
    "d2d4 g8f6 c2c4 e7e6 g2g3 d7d5 f1g2 f8e7 g1f3 e8g8",
    # Dutch
    "d2d4 f7f5 g2g3 g8f6 f1g2 e7e6 g1f3 f8e7",
    # London
    "d2d4 d7d5 g1f3 g8f6 c1f4 c7c5 e2e3 b8c6 c2c3",
    # Trompowsky
    "d2d4 g8f6 c1g5 e7e6 e2e4 h7h6 g5f6 d8f6",

    # === c4 ===
    # English symmetric
    "c2c4 e7e5 b1c3 g8f6 g2g3 d7d5 c4d5 f6d5",
    "c2c4 e7e5 b1c3 b8c6 g2g3 g7g6 f1g2 f8g7",
    # English Anglo-Indian
    "c2c4 g8f6 b1c3 e7e6 g1f3 d7d5",

    # === Nf3 ===
    # Réti
    "g1f3 d7d5 c2c4 e7e6 g2g3 g8f6 f1g2 f8e7 e1g1 e8g8",
    "g1f3 g8f6 c2c4 g7g6 b1c3 f8g7 d2d4",

    # Bird's
    "f2f4 d7d5 g1f3 g8f6 e2e3 g7g6 f1e2 f8g7",
]


def encode_move(board, move):
    """Кодирует chess.Move в 16-битный polyglot формат."""
    from_sq = move.from_square
    to_sq = move.to_square
    # Polyglot castling: король «берёт» свою ладью.
    if board.is_castling(move):
        if board.is_kingside_castling(move):
            to_sq = chess.H1 if board.turn == chess.WHITE else chess.H8
        else:
            to_sq = chess.A1 if board.turn == chess.WHITE else chess.A8
    ff = chess.square_file(from_sq)
    fr = chess.square_rank(from_sq)
    tf = chess.square_file(to_sq)
    tr = chess.square_rank(to_sq)
    promo = 0
    if move.promotion == chess.KNIGHT: promo = 1
    elif move.promotion == chess.BISHOP: promo = 2
    elif move.promotion == chess.ROOK: promo = 3
    elif move.promotion == chess.QUEEN: promo = 4
    return tf | (tr << 3) | (ff << 6) | (fr << 9) | (promo << 12)


def main():
    # key -> {move_enc -> weight}
    entries = {}
    bad = 0
    for line in OPENINGS:
        board = chess.Board()
        for uci in line.split():
            try:
                move = chess.Move.from_uci(uci)
            except Exception:
                bad += 1; break
            if move not in board.legal_moves:
                print(f"WARN: нелегальный ход {uci} в {line[:50]}...")
                bad += 1
                break
            key = chess.polyglot.zobrist_hash(board)
            m_enc = encode_move(board, move)
            entries.setdefault(key, {})
            entries[key][m_enc] = entries[key].get(m_enc, 0) + 1
            board.push(move)

    with OUT.open("wb") as f:
        for key in sorted(entries.keys()):
            for m_enc, weight in entries[key].items():
                # 16 байт: key (8), move (2), weight (2), learn (4), big-endian
                f.write(struct.pack(">QHHI", key, m_enc, weight, 0))

    total = sum(len(v) for v in entries.values())
    print(f"Записано {total} записей ({len(entries)} уникальных позиций) → {OUT}")
    if bad:
        print(f"Плохих линий: {bad}")


if __name__ == "__main__":
    main()
