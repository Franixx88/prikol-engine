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
#include <algorithm>

using namespace chess;

static Move parse_uci_move(Position& p, const std::string& s) {
    MoveList moves;
    generate_legal(p, moves);
    for (auto& m : moves) if (move_to_uci(m) == s) return m;
    return Move{};
}

// OpenBench-совместимый bench: детерминированный поиск фиксированного набора
// позиций на фиксированную глубину. Итоговая строка "<nodes> nodes <nps> nps"
// служит подписью сборки (должна совпадать на всех машинах).
static int run_bench(int depth) {
    static const char* BENCH_FENS[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
        "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2pP/R2Q1RK1 w kq - 0 1",
        "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
        "r1bq1rk1/ppp2ppp/2np1n2/2b1p3/2B1P3/2NP1N2/PPP2PPP/R1BQ1RK1 w - - 0 7",
        "2kr3q/1ppn4/p2p1b1n/P2P1pNB/7P/4RP2/1PP3P1/1KB4Q b - - 0 17",
        "8/8/8/4k3/4P3/4K3/8/8 w - - 0 1",
        "1r4k1/4Rp1p/3p2p1/1qpPb3/8/1P4PP/2Q2PB1/6K1 w - - 0 1",
        "4k3/4P3/8/8/8/8/8/4K3 b - - 0 1",
    };
    Searcher bench_searcher;        // свежее состояние: TT/история/киллеры с нуля
    int64_t total_nodes = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (const char* fen : BENCH_FENS) {
        Position p;
        p.set_fen(fen);
        SearchLimits lim;
        lim.max_depth = depth;
        lim.max_time_ms = 3600000;  // depth-limited, время не вмешивается
        SearchResult r = bench_searcher.search(p, lim);
        total_nodes += r.nodes;
    }
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    int64_t nps = ms > 0 ? total_nodes * 1000 / ms : total_nodes;
    std::cout << total_nodes << " nodes " << nps << " nps" << std::endl;
    return 0;
}

int main(int argc, char** argv) {
    init_zobrist();
    init_attacks();
    Position pos;
    pos.set_startpos();
    Searcher searcher;

    // Командная строка: bench (OpenBench вызывает `./engine bench`)
    if (argc >= 2 && std::string(argv[1]) == "bench") {
        int d = (argc >= 3) ? std::stoi(argv[2]) : 11;
        return run_bench(d);
    }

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
            std::cout << "option name Hash type spin default 48 min 1 max 4096" << std::endl;
            std::cout << "option name Threads type spin default 1 min 1 max 64" << std::endl;
            std::cout << "uciok" << std::endl;
        } else if (token == "setoption") {
            // формат: setoption name <Имя> value <значение>
            std::string sub, name, vtok, value;
            is >> sub >> name >> vtok >> value;
            if (name == "Hash" && !value.empty())
                searcher.set_hash_mb(std::stoi(value));
            else if (name == "Threads" && !value.empty())
                searcher.set_threads(std::stoi(value));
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
            std::string sub;
            int wtime = -1, btime = -1, winc = 0, binc = 0, movetime = -1, depth = -1, movestogo = 0;
            while (is >> sub) {
                if (sub == "wtime") is >> wtime;
                else if (sub == "btime") is >> btime;
                else if (sub == "winc") is >> winc;
                else if (sub == "binc") is >> binc;
                else if (sub == "movetime") is >> movetime;
                else if (sub == "movestogo") is >> movestogo;
                else if (sub == "depth") is >> depth;
                else if (sub == "infinite") lim.infinite = true;
            }
            // Тайм-менеджмент: вычисляем МЯГКИЙ (оптимум, между итерациями) и
            // ЖЁСТКИЙ (максимум, прерывание в time_up) бюджеты.
            const int64_t OVERHEAD = 30;  // запас на задержку GUI/процесса
            if (lim.infinite) {
                lim.max_time_ms = 0; lim.soft_time_ms = 0;
            } else if (depth > 0) {
                lim.max_depth = depth; lim.max_time_ms = 3600000; lim.soft_time_ms = 0;
            } else if (movetime > 0) {
                lim.max_time_ms = std::max<int64_t>(1, movetime - OVERHEAD);
                lim.soft_time_ms = lim.max_time_ms;
            } else {
                int64_t t   = (pos.stm == WHITE) ? wtime : btime;
                int64_t inc = (pos.stm == WHITE) ? winc : binc;
                if (t < 0) {                       // часов нет — дефолт 2с
                    lim.max_time_ms = 2000; lim.soft_time_ms = 2000;
                } else {
                    int64_t soft, hard;
                    if (movestogo > 0) {           // до контроля movestogo ходов
                        soft = t / movestogo + inc * 3 / 4;
                        hard = std::min<int64_t>(t * 7 / 10, soft * 5);
                    } else {                       // sudden death + инкремент
                        soft = t / 20 + inc * 3 / 4;
                        hard = std::min<int64_t>(t * 2 / 5, soft * 6);
                    }
                    int64_t avail = std::max<int64_t>(1, t - OVERHEAD);
                    soft = std::min(soft, avail);
                    hard = std::min(hard, avail);
                    if (soft > hard) soft = hard;
                    lim.soft_time_ms = std::max<int64_t>(1, soft);
                    lim.max_time_ms  = std::max<int64_t>(1, hard);
                }
            }
            SearchResult res = searcher.search(pos, lim);
            std::cout << "bestmove " << move_to_uci(res.best) << std::endl;
        } else if (token == "stop") {
            searcher.stop_flag = true;
        } else if (token == "bench") {
            int d = 11;
            is >> d;
            run_bench(d);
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
