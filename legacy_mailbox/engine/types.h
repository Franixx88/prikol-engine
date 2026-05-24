#pragma once
#include <cstdint>
#include <string>

namespace chess {

enum Color : int { WHITE = 0, BLACK = 1 };

enum PieceType : int {
    PT_NONE = 0,
    PT_PAWN = 1, PT_KNIGHT = 2, PT_BISHOP = 3,
    PT_ROOK = 4, PT_QUEEN = 5, PT_KING = 6
};

// Piece encoding: color * 8 + type. 0 = empty.
inline int make_piece(Color c, PieceType pt) { return (int)c * 8 + (int)pt; }
inline Color color_of(int piece) { return (Color)(piece >> 3); }
inline PieceType type_of(int piece) { return (PieceType)(piece & 7); }

constexpr int NO_SQ = -1;

// Move flags
enum MoveFlag : uint8_t {
    MF_QUIET     = 0,
    MF_DPP       = 1, // double pawn push
    MF_KCASTLE   = 2,
    MF_QCASTLE   = 3,
    MF_CAPTURE   = 4,
    MF_EP        = 5,
    MF_PROMO_N   = 8,
    MF_PROMO_B   = 9,
    MF_PROMO_R   = 10,
    MF_PROMO_Q   = 11,
    MF_PROMO_NC  = 12,
    MF_PROMO_BC  = 13,
    MF_PROMO_RC  = 14,
    MF_PROMO_QC  = 15
};

struct Move {
    uint8_t from = 0, to = 0, flag = 0;
    uint16_t score = 0; // for move ordering
    bool is_promo() const { return flag >= MF_PROMO_N; }
    bool is_capture() const { return flag == MF_CAPTURE || flag == MF_EP || flag >= MF_PROMO_NC; }
    PieceType promo_type() const {
        switch (flag & 11) {
            case MF_PROMO_N: return PT_KNIGHT;
            case MF_PROMO_B: return PT_BISHOP;
            case MF_PROMO_R: return PT_ROOK;
            case MF_PROMO_Q: return PT_QUEEN;
            default: return PT_NONE;
        }
    }
    bool operator==(const Move& o) const { return from == o.from && to == o.to && flag == o.flag; }
};

inline std::string sq_to_str(int s) {
    if (s < 0 || s > 63) return "-";
    char buf[3];
    buf[0] = 'a' + (s & 7);
    buf[1] = '1' + (s >> 3);
    buf[2] = 0;
    return std::string(buf);
}

inline int str_to_sq(const std::string& s) {
    if (s.size() < 2) return NO_SQ;
    int f = s[0] - 'a';
    int r = s[1] - '1';
    if (f < 0 || f > 7 || r < 0 || r > 7) return NO_SQ;
    return r * 8 + f;
}

inline std::string move_to_uci(const Move& m) {
    std::string s = sq_to_str(m.from) + sq_to_str(m.to);
    if (m.is_promo()) {
        char c = 'q';
        switch (m.promo_type()) {
            case PT_KNIGHT: c = 'n'; break;
            case PT_BISHOP: c = 'b'; break;
            case PT_ROOK:   c = 'r'; break;
            case PT_QUEEN:  c = 'q'; break;
            default: break;
        }
        s += c;
    }
    return s;
}

} // namespace chess
