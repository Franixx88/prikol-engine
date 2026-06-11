#pragma once
#include <cstdint>
#include <string>

namespace chess {

using BB = uint64_t;

enum Color : int { WHITE = 0, BLACK = 1, NO_COLOR = 2 };
inline Color operator~(Color c) { return Color(c ^ 1); }

enum PieceType : int {
    PT_NONE = 0,
    PAWN = 1, KNIGHT = 2, BISHOP = 3,
    ROOK = 4, QUEEN = 5, KING = 6,
    PT_NB = 7
};

// Piece encoding: c*8 + pt. WHITE=0..6, BLACK=8..14. 0 = empty.
enum Piece : int {
    NO_PIECE = 0,
    W_PAWN = 1, W_KNIGHT = 2, W_BISHOP = 3, W_ROOK = 4, W_QUEEN = 5, W_KING = 6,
    B_PAWN = 9, B_KNIGHT = 10, B_BISHOP = 11, B_ROOK = 12, B_QUEEN = 13, B_KING = 14,
    PIECE_NB = 16
};

inline Piece make_piece(Color c, PieceType pt) { return Piece((int)c * 8 + (int)pt); }
inline Color color_of(Piece p) { return Color(p >> 3); }
inline PieceType type_of(Piece p) { return PieceType(p & 7); }

// Squares: a1=0 ... h8=63
enum Square : int { SQ_NONE = 64 };
inline int file_of(int s) { return s & 7; }
inline int rank_of(int s) { return s >> 3; }
inline int make_sq(int f, int r) { return r * 8 + f; }
inline int flip_v(int s) { return s ^ 56; }   // mirror vertically (rank flip)

// Directions for shifts (in bitboard space, NOT in square index).
enum Dir : int {
    NORTH = 8, SOUTH = -8, EAST = 1, WEST = -1,
    NORTH_EAST = 9, NORTH_WEST = 7,
    SOUTH_EAST = -7, SOUTH_WEST = -9
};

// Move encoding — 16 bits: from (6), to (6), flag (4)
enum MoveFlag : uint8_t {
    MF_QUIET = 0, MF_DPP = 1, MF_KCASTLE = 2, MF_QCASTLE = 3,
    MF_CAPTURE = 4, MF_EP = 5,
    MF_PROMO_N = 8, MF_PROMO_B = 9, MF_PROMO_R = 10, MF_PROMO_Q = 11,
    MF_PROMO_NC = 12, MF_PROMO_BC = 13, MF_PROMO_RC = 14, MF_PROMO_QC = 15
};

struct Move {
    uint16_t data = 0;
    int32_t score = 0;
    Move() = default;
    Move(int from, int to, uint8_t flag) : data((uint16_t)((from & 63) | ((to & 63) << 6) | ((flag & 15) << 12))) {}
    int from() const { return data & 63; }
    int to() const { return (data >> 6) & 63; }
    uint8_t flag() const { return (data >> 12) & 15; }
    bool is_promo() const { return flag() >= MF_PROMO_N; }
    bool is_capture() const { uint8_t f = flag(); return f == MF_CAPTURE || f == MF_EP || f >= MF_PROMO_NC; }
    PieceType promo_type() const {
        switch (flag() & 11) {
            case MF_PROMO_N: return KNIGHT;
            case MF_PROMO_B: return BISHOP;
            case MF_PROMO_R: return ROOK;
            case MF_PROMO_Q: return QUEEN;
            default: return PT_NONE;
        }
    }
    bool is_null() const { return data == 0; }
    bool operator==(const Move& o) const { return data == o.data; }
    bool operator!=(const Move& o) const { return data != o.data; }
};

inline std::string sq_to_str(int s) {
    if (s < 0 || s > 63) return "-";
    char buf[3] = { (char)('a' + (s & 7)), (char)('1' + (s >> 3)), 0 };
    return std::string(buf);
}

inline int str_to_sq(const std::string& s) {
    if (s.size() < 2) return -1;
    int f = s[0] - 'a', r = s[1] - '1';
    if (f < 0 || f > 7 || r < 0 || r > 7) return -1;
    return r * 8 + f;
}

inline std::string move_to_uci(const Move& m) {
    std::string s = sq_to_str(m.from()) + sq_to_str(m.to());
    if (m.is_promo()) {
        char c = 'q';
        switch (m.promo_type()) {
            case KNIGHT: c = 'n'; break;
            case BISHOP: c = 'b'; break;
            case ROOK:   c = 'r'; break;
            case QUEEN:  c = 'q'; break;
            default: break;
        }
        s += c;
    }
    return s;
}

} // namespace chess
