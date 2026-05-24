#include "board.h"
#include "movegen.h"
#include "search.h"
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

using namespace chess;

static Move parse_uci_move(Board& b, const std::string& s) {
    MoveList moves;
    generate_legal(b, moves);
    for (auto& m : moves) {
        if (move_to_uci(m) == s) return m;
    }
    return Move{};
}

int main() {
    init_zobrist();
    Board board;
    board.set_startpos();
    Searcher searcher;

    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream is(line);
        std::string token;
        is >> token;

        if (token == "uci") {
            std::cout << "id name PrikolEngine 0.1" << std::endl;
            std::cout << "id author franix" << std::endl;
            std::cout << "uciok" << std::endl;
        } else if (token == "isready") {
            std::cout << "readyok" << std::endl;
        } else if (token == "ucinewgame") {
            board.set_startpos();
        } else if (token == "position") {
            std::string sub;
            is >> sub;
            if (sub == "startpos") {
                board.set_startpos();
                is >> sub; // expect "moves" or eof
            } else if (sub == "fen") {
                std::string fen, t;
                for (int i = 0; i < 6 && is >> t; ++i) {
                    if (i) fen += " ";
                    fen += t;
                }
                board.set_fen(fen);
                is >> sub; // "moves" or eof
            }
            if (sub == "moves") {
                std::string mv;
                while (is >> mv) {
                    Move m = parse_uci_move(board, mv);
                    if (m.from == 0 && m.to == 0 && m.flag == 0) break;
                    board.make_move(m);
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
            else if (board.stm == WHITE && wtime > 0) lim.max_time_ms = wtime / 30 + winc / 2;
            else if (board.stm == BLACK && btime > 0) lim.max_time_ms = btime / 30 + binc / 2;
            if (depth > 0) { lim.max_depth = depth; lim.max_time_ms = 60000; }

            SearchResult res = searcher.search(board, lim);
            std::cout << "bestmove " << move_to_uci(res.best) << std::endl;
        } else if (token == "stop") {
            searcher.stop_flag = true;
        } else if (token == "quit") {
            break;
        } else if (token == "d") {
            std::cout << board.to_fen() << std::endl;
        }
    }
    return 0;
}
