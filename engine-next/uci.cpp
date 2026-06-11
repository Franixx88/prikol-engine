#include "position.h"
#include "movegen.h"
#include "attacks.h"
#include "search.h"
#include "eval.h"
#include "nnue.h"
#include "nnue_halfkp.h"
#include <iostream>
#include <sstream>
#include <string>
#include <chrono>

using namespace chess;

static Move parse_uci_move(Position& p, const std::string& s) {
    MoveList moves;
    generate_legal(p, moves);
    for (auto& m : moves) if (move_to_uci(m) == s) return m;
    return Move{};
}

int main(int argc, char** argv) {
    init_zobrist();
    init_attacks();
    Position pos;
    pos.set_startpos();
    Searcher searcher;

    // Командная строка: perft проверка
    if (argc >= 2 && std::string(argv[1]) == "perft") {
        int max_depth = (argc >= 3) ? std::stoi(argv[2]) : 5;
        struct Case { const char* fen; int depth; uint64_t expected; const char* name; };
        Case cases[] = {
            {"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 5, 4865609, "startpos"},
            {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 4, 4085603, "kiwipete"},
            {"8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 5, 674624, "pos3"},
            {"r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2pP/R2Q1RK1 w kq - 0 1", 4, 438345, "pos4"},
            {"rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 4, 2103487, "pos5"},
        };
        for (auto& c : cases) {
            Position pp;
            pp.set_fen(c.fen);
            int d = std::min(c.depth, max_depth);
            auto t0 = std::chrono::steady_clock::now();
            uint64_t n = perft(pp, d);
            auto el = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
            uint64_t expected = (d == c.depth) ? c.expected : 0;
            bool ok = (expected == 0) || (n == expected);
            std::cout << c.name << " depth " << d << ": " << n
                      << " (expected " << (expected ? std::to_string(expected) : std::string("?"))
                      << ") " << (ok ? "OK" : "FAIL")
                      << " in " << el << "ms";
            if (el > 0) std::cout << " (" << (n / (el * 1000)) << " Mnps)";
            std::cout << std::endl;
        }
        return 0;
    }

    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream is(line);
        std::string token;
        is >> token;

        if (token == "uci") {
            std::cout << "id name PrikolEngine NEXT 0.2" << std::endl;
            std::cout << "id author franix" << std::endl;
            std::cout << "uciok" << std::endl;
        } else if (token == "isready") {
            std::cout << "readyok" << std::endl;
        } else if (token == "ucinewgame") {
            pos.set_startpos();
        } else if (token == "position") {
            std::string sub;
            is >> sub;
            if (sub == "startpos") {
                pos.set_startpos();
                is >> sub;
            } else if (sub == "fen") {
                std::string fen, t;
                for (int i = 0; i < 6 && is >> t; ++i) {
                    if (i) fen += " ";
                    fen += t;
                }
                pos.set_fen(fen);
                is >> sub;
            }
            if (sub == "moves") {
                std::string mv;
                while (is >> mv) {
                    Move m = parse_uci_move(pos, mv);
                    if (m.is_null()) break;
                    pos.make_move(m);
                }
            }
        } else if (token == "go") {
            SearchLimits lim;
            lim.max_time_ms = 2000;
            std::string sub;
            int wtime = -1, btime = -1, winc = 0, binc = 0, movetime = -1, depth = -1;
            while (is >> sub) {
                if (sub == "wtime") is >> wtime;
                else if (sub == "btime") is >> btime;
                else if (sub == "winc") is >> winc;
                else if (sub == "binc") is >> binc;
                else if (sub == "movetime") is >> movetime;
                else if (sub == "depth") is >> depth;
                else if (sub == "infinite") lim.infinite = true;
            }
            if (movetime > 0) lim.max_time_ms = movetime;
            else if (pos.stm == WHITE && wtime > 0) lim.max_time_ms = wtime / 25 + winc * 3 / 4;
            else if (pos.stm == BLACK && btime > 0) lim.max_time_ms = btime / 25 + binc * 3 / 4;
            if (depth > 0) { lim.max_depth = depth; lim.max_time_ms = 600000; }
            SearchResult res = searcher.search(pos, lim);
            std::cout << "bestmove " << move_to_uci(res.best) << std::endl;
        } else if (token == "stop") {
            searcher.stop_flag = true;
        } else if (token == "perft") {
            int d = 5;
            is >> d;
            auto t0 = std::chrono::steady_clock::now();
            uint64_t n = perft(pos, d);
            auto el = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
            std::cout << "perft(" << d << ") = " << n << " in " << el << "ms" << std::endl;
        } else if (token == "d") {
            std::cout << pos.to_fen() << std::endl;
        } else if (token == "eval") {
            // Статическая оценка по компонентам (white-POV) — отладка/книга.
            std::cout << "hce_white   = " << evaluate_hce_white(pos) << " cp" << std::endl;
#ifdef USE_HALFKP
            if (halfkp_available()) {
                int s = halfkp_eval_from_acc(pos.halfkp_acc, pos.stm);
                std::cout << "net_white   = " << ((pos.stm == WHITE) ? s : -s)
                          << " cp (HalfKA)" << std::endl;
            }
#else
            if (nnue_available())
                std::cout << "net_white   = " << nnue_eval(pos) << " cp (NNUE)" << std::endl;
#endif
            std::cout << "final (stm) = " << evaluate(pos) << " cp" << std::endl;
        } else if (token == "quit") {
            break;
        }
    }
    return 0;
}
