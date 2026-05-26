#include "position.h"
#include <sstream>
#include <random>
#include <cctype>
#include <cstring>

namespace chess {

uint64_t ZOB_PSQ[16][64];
uint64_t ZOB_CASTLE[16];
uint64_t ZOB_EP[8];
uint64_t ZOB_STM;

void init_zobrist() {
    std::mt19937_64 rng(0xC0FFEE12345ULL);
    for (int p = 0; p < 16; ++p)
        for (int s = 0; s < 64; ++s) ZOB_PSQ[p][s] = rng();
    for (int i = 0; i < 16; ++i) ZOB_CASTLE[i] = rng();
    for (int i = 0; i < 8; ++i) ZOB_EP[i] = rng();
    ZOB_STM = rng();
}

// Castling rights mask: clears the rights for moves involving these squares.
static uint8_t CR_MASK[64];
struct CRInit {
    CRInit() {
        for (int i = 0; i < 64; ++i) CR_MASK[i] = 0xF;
        CR_MASK[0]  = 0xF & ~CR_WQ;
        CR_MASK[4]  = 0xF & ~(CR_WK | CR_WQ);
        CR_MASK[7]  = 0xF & ~CR_WK;
        CR_MASK[56] = 0xF & ~CR_BQ;
        CR_MASK[60] = 0xF & ~(CR_BK | CR_BQ);
        CR_MASK[63] = 0xF & ~CR_BK;
    }
} _cr_init;

void Position::clear() {
    for (int i = 0; i < PT_NB; ++i) byType[i] = 0;
    byColor[0] = byColor[1] = 0;
    occ_all = 0;
    for (int i = 0; i < 64; ++i) board[i] = NO_PIECE;
    stm = WHITE;
    castling = 0;
    ep_sq = -1;
    halfmove = 0;
    fullmove = 1;
    king_sq[0] = king_sq[1] = -1;
    key = 0;
    accumulator.clear();
    std::memset(&halfkp_acc, 0, sizeof(halfkp_acc));
    halfkp_n_changes = 0;
    history.clear();
}

void Position::put(int sq, Piece p) {
    board[sq] = p;
    PieceType pt = type_of(p);
    Color c = color_of(p);
    BB b = sq_bb(sq);
    byType[pt] |= b;
    byColor[c] |= b;
    occ_all |= b;
    if (pt == KING) king_sq[c] = sq;
    accumulator.add_feature(piece_feature_idx(p, sq));
    // HalfKP: лог piece-change (обрабатывается в конце make_move).
    if (halfkp_n_changes < 8)
        halfkp_changes[halfkp_n_changes++] = {sq, p, false};
}

void Position::remove_piece(int sq) {
    Piece p = board[sq];
    if (!p) return;
    PieceType pt = type_of(p);
    Color c = color_of(p);
    BB b = ~sq_bb(sq);
    byType[pt] &= b;
    byColor[c] &= b;
    occ_all &= b;
    accumulator.sub_feature(piece_feature_idx(p, sq));
    board[sq] = NO_PIECE;
    if (halfkp_n_changes < 8)
        halfkp_changes[halfkp_n_changes++] = {sq, p, true};
}

void Position::compute_key() {
    uint64_t k = 0;
    for (int s = 0; s < 64; ++s) if (board[s]) k ^= ZOB_PSQ[board[s]][s];
    k ^= ZOB_CASTLE[castling];
    if (ep_sq >= 0) k ^= ZOB_EP[ep_sq & 7];
    if (stm == BLACK) k ^= ZOB_STM;
    key = k;
}

void Position::set_startpos() {
    set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

bool Position::set_fen(const std::string& fen) {
    clear();
    std::istringstream is(fen);
    std::string board_part, stm_part, castle_part, ep_part;
    int hm = 0, fm = 1;
    if (!(is >> board_part >> stm_part >> castle_part >> ep_part)) return false;
    is >> hm >> fm;

    int rank = 7, file = 0;
    for (char c : board_part) {
        if (c == '/') { rank--; file = 0; }
        else if (isdigit((unsigned char)c)) file += c - '0';
        else {
            Color col = isupper((unsigned char)c) ? WHITE : BLACK;
            PieceType pt = PT_NONE;
            switch (tolower(c)) {
                case 'p': pt = PAWN; break;
                case 'n': pt = KNIGHT; break;
                case 'b': pt = BISHOP; break;
                case 'r': pt = ROOK; break;
                case 'q': pt = QUEEN; break;
                case 'k': pt = KING; break;
                default: return false;
            }
            put(rank * 8 + file, make_piece(col, pt));
            file++;
        }
    }
    stm = (stm_part == "w") ? WHITE : BLACK;
    castling = 0;
    if (castle_part != "-") {
        for (char c : castle_part) {
            if (c == 'K') castling |= CR_WK;
            else if (c == 'Q') castling |= CR_WQ;
            else if (c == 'k') castling |= CR_BK;
            else if (c == 'q') castling |= CR_BQ;
        }
    }
    ep_sq = (ep_part == "-") ? -1 : str_to_sq(ep_part);
    halfmove = hm; fullmove = fm;
    compute_key();
    // HalfKP: после set_fen аккумулятор пуст — заполним полным refresh.
    // (put() во время парсинга обновлял только NnueAcc и halfkp_changes
    // буфер, но не halfkp_acc.)
    halfkp_refresh(*this, halfkp_acc);
    halfkp_n_changes = 0;
    return true;
}

std::string Position::to_fen() const {
    std::string out;
    for (int r = 7; r >= 0; --r) {
        int empty = 0;
        for (int f = 0; f < 8; ++f) {
            Piece p = board[r * 8 + f];
            if (!p) { empty++; continue; }
            if (empty) { out += std::to_string(empty); empty = 0; }
            char c = '?';
            switch (type_of(p)) {
                case PAWN: c = 'p'; break;
                case KNIGHT: c = 'n'; break;
                case BISHOP: c = 'b'; break;
                case ROOK: c = 'r'; break;
                case QUEEN: c = 'q'; break;
                case KING: c = 'k'; break;
                default: break;
            }
            if (color_of(p) == WHITE) c = toupper(c);
            out += c;
        }
        if (empty) out += std::to_string(empty);
        if (r) out += '/';
    }
    out += stm == WHITE ? " w " : " b ";
    std::string cr;
    if (castling & CR_WK) cr += 'K';
    if (castling & CR_WQ) cr += 'Q';
    if (castling & CR_BK) cr += 'k';
    if (castling & CR_BQ) cr += 'q';
    if (cr.empty()) cr = "-";
    out += cr;
    out += " ";
    out += (ep_sq < 0) ? "-" : sq_to_str(ep_sq);
    out += " " + std::to_string(halfmove) + " " + std::to_string(fullmove);
    return out;
}

BB Position::attackers_to(int sq, BB occ) const {
    return (PAWN_ATTACKS[BLACK][sq] & pieces(WHITE, PAWN))
         | (PAWN_ATTACKS[WHITE][sq] & pieces(BLACK, PAWN))
         | (KNIGHT_ATTACKS[sq] & byType[KNIGHT])
         | (KING_ATTACKS[sq] & byType[KING])
         | (rook_attacks(sq, occ) & (byType[ROOK] | byType[QUEEN]))
         | (bishop_attacks(sq, occ) & (byType[BISHOP] | byType[QUEEN]));
}

bool Position::sq_attacked(int sq, Color by) const {
    return (attackers_to(sq, occ_all) & byColor[by]) != 0;
}

bool Position::has_non_pawn_material(Color c) const {
    return (byColor[c] & ~(byType[PAWN] | byType[KING])) != 0;
}

void Position::make_move(const Move& m) {
    Undo u;
    u.move = m;
    u.captured = NO_PIECE;
    u.ep_sq = ep_sq;
    u.castling = castling;
    u.halfmove = halfmove;
    u.key = key;
    // HalfKP: снапшот аккумулятора в Undo, очищаем буфер изменений.
    u.halfkp_acc_snapshot = halfkp_acc;
    halfkp_n_changes = 0;
    // Запоминаем позиции королей ДО move (понадобится для решения "был ли
    // полный refresh нужен для соответствующей перспективы").
    int wk_before = king_sq[WHITE];
    int bk_before = king_sq[BLACK];

    int from = m.from(), to = m.to();
    Piece piece = board[from];
    PieceType pt = type_of(piece);
    Color us = stm, them = ~us;
    uint8_t flag = m.flag();

    if (ep_sq >= 0) key ^= ZOB_EP[ep_sq & 7];
    key ^= ZOB_CASTLE[castling];

    halfmove++;

    // Capture handling
    if (flag == MF_EP) {
        int cap_sq = (us == WHITE) ? to - 8 : to + 8;
        u.captured = board[cap_sq];
        key ^= ZOB_PSQ[u.captured][cap_sq];
        remove_piece(cap_sq);
        halfmove = 0;
    } else if (m.is_capture()) {
        u.captured = board[to];
        key ^= ZOB_PSQ[u.captured][to];
        remove_piece(to);
        halfmove = 0;
    }

    // Move piece
    key ^= ZOB_PSQ[piece][from];
    remove_piece(from);

    Piece dest_piece = piece;
    if (m.is_promo()) dest_piece = make_piece(us, m.promo_type());
    put(to, dest_piece);
    key ^= ZOB_PSQ[dest_piece][to];

    if (pt == PAWN) halfmove = 0;

    // Castling rook hop
    if (flag == MF_KCASTLE) {
        int rf = (us == WHITE) ? 7 : 63;
        int rt = (us == WHITE) ? 5 : 61;
        Piece rp = board[rf];
        remove_piece(rf);
        put(rt, rp);
        key ^= ZOB_PSQ[rp][rf];
        key ^= ZOB_PSQ[rp][rt];
    } else if (flag == MF_QCASTLE) {
        int rf = (us == WHITE) ? 0 : 56;
        int rt = (us == WHITE) ? 3 : 59;
        Piece rp = board[rf];
        remove_piece(rf);
        put(rt, rp);
        key ^= ZOB_PSQ[rp][rf];
        key ^= ZOB_PSQ[rp][rt];
    }

    castling &= CR_MASK[from] & CR_MASK[to];

    ep_sq = -1;
    if (flag == MF_DPP) {
        ep_sq = (us == WHITE) ? from + 8 : from - 8;
        key ^= ZOB_EP[ep_sq & 7];
    }
    key ^= ZOB_CASTLE[castling];

    stm = them;
    key ^= ZOB_STM;
    if (us == BLACK) fullmove++;

    history.push_back(u);
    (void)them;

    // === HalfKP: обработка piece-changes ===
    // Король в фичах HalfKP не представлен (он сам якорь), поэтому:
    //   - если white king сдвинулся → full refresh white-перспективы;
    //     для black-перспективы король движение не меняет фич, только
    //     возможные капчуры/прочие изменения через буфер.
    //   - симметрично для black king.
    bool wk_moved = (wk_before != king_sq[WHITE]);
    bool bk_moved = (bk_before != king_sq[BLACK]);
    if (wk_moved || bk_moved) {
        // Полный refresh — потом ниже инкремент НЕ применяем для refreshed
        // стороны (full refresh уже включает все фичи).
        if (wk_moved && bk_moved) {
            // Теоретически невозможно за один ход, но на всякий случай.
            halfkp_refresh(*this, halfkp_acc);
        } else {
            // Refresh только одной перспективы; для другой будем применять
            // инкремент из буфера ниже.
            int wk = king_sq[WHITE], bk = king_sq[BLACK];
            int bk_mirror = bk ^ 56;
            int32_t* dst = wk_moved ? halfkp_acc.w : halfkp_acc.b;
            for (int i = 0; i < NNUE_HKP_HIDDEN; ++i)
                dst[i] = (int32_t)NNUE_HKP_L1_B[i];
            // Сканируем доску и накапливаем активные фичи для обновляемой
            // перспективы.
            for (int sq = 0; sq < 64; ++sq) {
                Piece p = board[sq];
                if (!p) continue;
                PieceType pt2 = type_of(p);
                if (pt2 == KING) continue;
                int p_type = (int)pt2 - 1;
                Color pc = color_of(p);
                int idx;
                if (wk_moved) {
                    int color_rel = (pc == WHITE) ? 0 : 1;
                    idx = halfkp_feature_idx(wk, sq, p_type, color_rel);
                } else {
                    int color_rel = (pc == BLACK) ? 0 : 1;
                    idx = halfkp_feature_idx(bk_mirror, sq ^ 56, p_type, color_rel);
                }
                const int16_t* row = NNUE_HKP_L1_W[idx];
                for (int i = 0; i < NNUE_HKP_HIDDEN; ++i)
                    dst[i] += (int32_t)row[i];
            }
        }
    }
    // Инкрементальный апдейт второй (или обеих, если ни один король не
    // двигался) перспективы по логу halfkp_changes.
    if (!wk_moved || !bk_moved) {
        int wk = king_sq[WHITE], bk = king_sq[BLACK];
        for (int k = 0; k < halfkp_n_changes; ++k) {
            int sq = halfkp_changes[k].sq;
            Piece p  = halfkp_changes[k].piece;
            bool rem = halfkp_changes[k].removed;
            int w_idx, b_idx;
            halfkp_piece_features(wk, bk, sq, (int)p, w_idx, b_idx);
            if (w_idx >= 0 && !wk_moved) {
                if (rem) halfkp_acc.sub_idx(w_idx, true);
                else     halfkp_acc.add_idx(w_idx, true);
            }
            if (b_idx >= 0 && !bk_moved) {
                if (rem) halfkp_acc.sub_idx(b_idx, false);
                else     halfkp_acc.add_idx(b_idx, false);
            }
        }
    }
}

void Position::unmake_move() {
    Undo u = history.back();
    history.pop_back();
    Move m = u.move;
    int from = m.from(), to = m.to();
    uint8_t flag = m.flag();

    stm = ~stm;
    Color us = stm;
    if (us == BLACK) fullmove--;

    Piece dest_piece = board[to];
    Piece orig_piece = dest_piece;
    if (m.is_promo()) orig_piece = make_piece(us, PAWN);

    remove_piece(to);
    put(from, orig_piece);

    if (flag == MF_EP) {
        int cap_sq = (us == WHITE) ? to - 8 : to + 8;
        put(cap_sq, u.captured);
    } else if (m.is_capture()) {
        put(to, u.captured);
    }

    if (flag == MF_KCASTLE) {
        int rf = (us == WHITE) ? 7 : 63;
        int rt = (us == WHITE) ? 5 : 61;
        Piece rp = board[rt];
        remove_piece(rt);
        put(rf, rp);
    } else if (flag == MF_QCASTLE) {
        int rf = (us == WHITE) ? 0 : 56;
        int rt = (us == WHITE) ? 3 : 59;
        Piece rp = board[rt];
        remove_piece(rt);
        put(rf, rp);
    }

    ep_sq = u.ep_sq;
    castling = u.castling;
    halfmove = u.halfmove;
    key = u.key;
    // HalfKP: восстановление аккумулятора из снапшота. Put/remove во время
    // unmake пишут в halfkp_changes, но эти записи будут перезаписаны при
    // следующем make_move (он начинается с halfkp_n_changes = 0).
    halfkp_acc = u.halfkp_acc_snapshot;
}

void Position::make_null_move() {
    Undo u;
    u.move = Move{};
    u.ep_sq = ep_sq;
    u.castling = castling;
    u.halfmove = halfmove;
    u.key = key;
    if (ep_sq >= 0) { key ^= ZOB_EP[ep_sq & 7]; ep_sq = -1; }
    stm = ~stm;
    key ^= ZOB_STM;
    halfmove++;
    history.push_back(u);
}

void Position::unmake_null_move() {
    Undo u = history.back();
    history.pop_back();
    stm = ~stm;
    ep_sq = u.ep_sq;
    castling = u.castling;
    halfmove = u.halfmove;
    key = u.key;
}

} // namespace chess
