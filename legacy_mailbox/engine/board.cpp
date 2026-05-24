#include "board.h"
#include <sstream>
#include <random>
#include <cstring>
#include <cctype>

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

void Board::clear() {
    for (int i = 0; i < 64; ++i) squares[i] = 0;
    stm = WHITE; castling = 0; ep_sq = NO_SQ;
    halfmove = 0; fullmove = 1;
    king_sq[0] = king_sq[1] = NO_SQ;
    history.clear(); key = 0;
}

void Board::put(int sq, int piece) {
    squares[sq] = piece;
    if (type_of(piece) == PT_KING) king_sq[color_of(piece)] = sq;
}
void Board::remove(int sq) { squares[sq] = 0; }

void Board::compute_key() {
    uint64_t k = 0;
    for (int s = 0; s < 64; ++s) if (squares[s]) k ^= ZOB_PSQ[squares[s]][s];
    k ^= ZOB_CASTLE[castling];
    if (ep_sq != NO_SQ) k ^= ZOB_EP[ep_sq & 7];
    if (stm == BLACK) k ^= ZOB_STM;
    key = k;
}

void Board::set_startpos() {
    set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

bool Board::set_fen(const std::string& fen) {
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
                case 'p': pt = PT_PAWN; break;
                case 'n': pt = PT_KNIGHT; break;
                case 'b': pt = PT_BISHOP; break;
                case 'r': pt = PT_ROOK; break;
                case 'q': pt = PT_QUEEN; break;
                case 'k': pt = PT_KING; break;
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
    ep_sq = (ep_part == "-") ? NO_SQ : str_to_sq(ep_part);
    halfmove = hm; fullmove = fm;
    compute_key();
    return true;
}

std::string Board::to_fen() const {
    std::string out;
    for (int r = 7; r >= 0; --r) {
        int empty = 0;
        for (int f = 0; f < 8; ++f) {
            int p = squares[r * 8 + f];
            if (!p) { empty++; continue; }
            if (empty) { out += std::to_string(empty); empty = 0; }
            char c = ' ';
            switch (type_of(p)) {
                case PT_PAWN: c = 'p'; break;
                case PT_KNIGHT: c = 'n'; break;
                case PT_BISHOP: c = 'b'; break;
                case PT_ROOK: c = 'r'; break;
                case PT_QUEEN: c = 'q'; break;
                case PT_KING: c = 'k'; break;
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
    out += ep_sq == NO_SQ ? "-" : sq_to_str(ep_sq);
    out += " " + std::to_string(halfmove) + " " + std::to_string(fullmove);
    return out;
}

// Attack detection
static const int KNIGHT_DELTAS_F[8] = {1,2,2,1,-1,-2,-2,-1};
static const int KNIGHT_DELTAS_R[8] = {2,1,-1,-2,-2,-1,1,2};
static const int KING_DELTAS_F[8] = {-1,0,1,-1,1,-1,0,1};
static const int KING_DELTAS_R[8] = {-1,-1,-1,0,0,1,1,1};

bool Board::sq_attacked(int sq, Color by) const {
    int sr = sq >> 3, sf = sq & 7;
    // pawn attacks
    int pdir = (by == WHITE) ? -1 : 1; // pawn coming from this direction attacks sq
    int pr = sr + pdir;
    if (pr >= 0 && pr < 8) {
        for (int df : {-1, 1}) {
            int pf = sf + df;
            if (pf < 0 || pf > 7) continue;
            int p = squares[pr * 8 + pf];
            if (p && color_of(p) == by && type_of(p) == PT_PAWN) return true;
        }
    }
    // knight
    for (int i = 0; i < 8; ++i) {
        int r = sr + KNIGHT_DELTAS_R[i], f = sf + KNIGHT_DELTAS_F[i];
        if (r < 0 || r > 7 || f < 0 || f > 7) continue;
        int p = squares[r * 8 + f];
        if (p && color_of(p) == by && type_of(p) == PT_KNIGHT) return true;
    }
    // king
    for (int i = 0; i < 8; ++i) {
        int r = sr + KING_DELTAS_R[i], f = sf + KING_DELTAS_F[i];
        if (r < 0 || r > 7 || f < 0 || f > 7) continue;
        int p = squares[r * 8 + f];
        if (p && color_of(p) == by && type_of(p) == PT_KING) return true;
    }
    // sliding: rook/queen (orthogonal), bishop/queen (diagonal)
    static const int DR[8] = {-1, 1, 0, 0, -1, -1, 1, 1};
    static const int DF[8] = { 0, 0,-1, 1, -1,  1,-1, 1};
    for (int d = 0; d < 8; ++d) {
        bool diag = d >= 4;
        int r = sr + DR[d], f = sf + DF[d];
        while (r >= 0 && r < 8 && f >= 0 && f < 8) {
            int p = squares[r * 8 + f];
            if (p) {
                if (color_of(p) == by) {
                    PieceType pt = type_of(p);
                    if (pt == PT_QUEEN) return true;
                    if (!diag && pt == PT_ROOK) return true;
                    if (diag && pt == PT_BISHOP) return true;
                }
                break;
            }
            r += DR[d]; f += DF[d];
        }
    }
    return false;
}

bool Board::in_check() const {
    return sq_attacked(king_sq[stm], (Color)(stm ^ 1));
}

// Castling rights mask: which rights get cleared when piece moves from/to square
static uint8_t CASTLE_MASK[64];
struct CastleMaskInit {
    CastleMaskInit() {
        for (int i = 0; i < 64; ++i) CASTLE_MASK[i] = 0xF;
        CASTLE_MASK[0]  = 0xF & ~CR_WQ; // a1
        CASTLE_MASK[4]  = 0xF & ~(CR_WK | CR_WQ); // e1
        CASTLE_MASK[7]  = 0xF & ~CR_WK; // h1
        CASTLE_MASK[56] = 0xF & ~CR_BQ; // a8
        CASTLE_MASK[60] = 0xF & ~(CR_BK | CR_BQ); // e8
        CASTLE_MASK[63] = 0xF & ~CR_BK; // h8
    }
} _castle_init;

void Board::make_move(const Move& m) {
    Undo u;
    u.move = m;
    u.captured = 0;
    u.ep_sq = ep_sq;
    u.castling = castling;
    u.halfmove = halfmove;
    u.key = key;

    int piece = squares[m.from];
    PieceType pt = type_of(piece);
    Color us = stm, them = (Color)(us ^ 1);

    // Remove ep from key
    if (ep_sq != NO_SQ) key ^= ZOB_EP[ep_sq & 7];
    key ^= ZOB_CASTLE[castling];

    halfmove++;

    // Handle capture
    if (m.flag == MF_EP) {
        int cap_sq = (us == WHITE) ? m.to - 8 : m.to + 8;
        u.captured = squares[cap_sq];
        key ^= ZOB_PSQ[u.captured][cap_sq];
        squares[cap_sq] = 0;
        halfmove = 0;
    } else if (m.is_capture()) {
        u.captured = squares[m.to];
        key ^= ZOB_PSQ[u.captured][m.to];
        halfmove = 0;
    }

    // Move piece
    key ^= ZOB_PSQ[piece][m.from];
    squares[m.from] = 0;

    int dest_piece = piece;
    if (m.is_promo()) {
        dest_piece = make_piece(us, m.promo_type());
    }
    squares[m.to] = dest_piece;
    key ^= ZOB_PSQ[dest_piece][m.to];

    if (pt == PT_KING) king_sq[us] = m.to;
    if (pt == PT_PAWN) halfmove = 0;

    // Castling rook move
    if (m.flag == MF_KCASTLE) {
        int rf = (us == WHITE) ? 7 : 63;
        int rt = (us == WHITE) ? 5 : 61;
        int rp = squares[rf];
        squares[rf] = 0; squares[rt] = rp;
        key ^= ZOB_PSQ[rp][rf]; key ^= ZOB_PSQ[rp][rt];
    } else if (m.flag == MF_QCASTLE) {
        int rf = (us == WHITE) ? 0 : 56;
        int rt = (us == WHITE) ? 3 : 59;
        int rp = squares[rf];
        squares[rf] = 0; squares[rt] = rp;
        key ^= ZOB_PSQ[rp][rf]; key ^= ZOB_PSQ[rp][rt];
    }

    // Update castling rights
    castling &= CASTLE_MASK[m.from] & CASTLE_MASK[m.to];

    // Update ep square
    ep_sq = NO_SQ;
    if (m.flag == MF_DPP) {
        ep_sq = (us == WHITE) ? m.from + 8 : m.from - 8;
        key ^= ZOB_EP[ep_sq & 7];
    }
    key ^= ZOB_CASTLE[castling];

    // Flip stm
    stm = them;
    key ^= ZOB_STM;
    if (us == BLACK) fullmove++;

    history.push_back(u);
}

void Board::make_null_move() {
    Undo u;
    u.move = Move{};
    u.captured = 0;
    u.ep_sq = ep_sq;
    u.castling = castling;
    u.halfmove = halfmove;
    u.key = key;
    if (ep_sq != NO_SQ) { key ^= ZOB_EP[ep_sq & 7]; ep_sq = NO_SQ; }
    stm = (Color)(stm ^ 1);
    key ^= ZOB_STM;
    halfmove++;
    history.push_back(u);
}

void Board::unmake_null_move() {
    Undo u = history.back();
    history.pop_back();
    stm = (Color)(stm ^ 1);
    ep_sq = u.ep_sq;
    castling = u.castling;
    halfmove = u.halfmove;
    key = u.key;
}

bool Board::has_non_pawn_material(Color c) const {
    for (int s = 0; s < 64; ++s) {
        int p = squares[s];
        if (!p || color_of(p) != c) continue;
        PieceType pt = type_of(p);
        if (pt != PT_PAWN && pt != PT_KING) return true;
    }
    return false;
}

void Board::unmake_move() {
    Undo u = history.back();
    history.pop_back();
    Move m = u.move;

    stm = (Color)(stm ^ 1);
    Color us = stm;
    if (us == BLACK) fullmove--;

    int dest_piece = squares[m.to];
    int orig_piece = dest_piece;
    if (m.is_promo()) orig_piece = make_piece(us, PT_PAWN);

    squares[m.from] = orig_piece;
    squares[m.to] = 0;
    if (type_of(orig_piece) == PT_KING) king_sq[us] = m.from;

    if (m.flag == MF_EP) {
        int cap_sq = (us == WHITE) ? m.to - 8 : m.to + 8;
        squares[cap_sq] = u.captured;
    } else if (m.is_capture()) {
        squares[m.to] = u.captured;
    }

    if (m.flag == MF_KCASTLE) {
        int rf = (us == WHITE) ? 7 : 63;
        int rt = (us == WHITE) ? 5 : 61;
        squares[rf] = squares[rt]; squares[rt] = 0;
    } else if (m.flag == MF_QCASTLE) {
        int rf = (us == WHITE) ? 0 : 56;
        int rt = (us == WHITE) ? 3 : 59;
        squares[rf] = squares[rt]; squares[rt] = 0;
    }

    ep_sq = u.ep_sq;
    castling = u.castling;
    halfmove = u.halfmove;
    key = u.key;
}

} // namespace chess
