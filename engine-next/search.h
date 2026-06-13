#pragma once
#include "position.h"
#include "movegen.h"
#include <atomic>
#include <chrono>
#include <vector>
#include <thread>
#include <memory>

namespace chess {

struct SearchLimits {
    int max_depth = 64;
    int64_t max_time_ms = 2000;   // ЖЁСТКИЙ предел: прерывает поиск в time_up()
    int64_t soft_time_ms = 0;     // МЯГКИЙ (оптимум): проверяется МЕЖДУ итерациями,
                                  // масштабируется нестабильностью; 0 = не задан
    bool infinite = false;
};

struct SearchResult {
    Move best;
    int score = 0;
    int depth = 0;
    int64_t nodes = 0;
};

// Per-thread изменяемое состояние поиска (Lazy SMP). Каждый поток держит свой
// экземпляр и свою КОПИЮ позиции; общими между потоками остаются только TT,
// стоп-флаг и тайминг (живут в Searcher). Методы поиска мутируют исключительно
// переданный ThreadData (+ общий TT с принимаемыми гонками) — поэтому один и
// тот же Searcher безопасно вызывать из N потоков.
struct ThreadData {
    Position pos;                  // собственная копия позиции
    int64_t nodes = 0;
    bool stopped = false;
    int id = 0;                    // 0 = главный поток

    Move killers[128][2];
    int history_h[16][64];
    Move counter_moves[64][64];
    Move prev_move_stack[256];
    int eval_stack[256];           // статическая оценка по ply (improving-эвристика)
    int cont_idx_stack[256];       // piece-to (piece*64+to) сделанного хода по ply
    int root_history_size = 0;

    // Результат потока (главный определяет ответ движка).
    Move best_move;
    int best_score = 0;
    int completed_depth = 0;
};

class Searcher {
public:
    Searcher();
    SearchResult search(Position& p, const SearchLimits& lim);
    std::atomic<bool> stop_flag{false};
    // UCI setoption Hash: пересоздаёт TT под заданный размер в МБ
    // (число записей округляется вниз до степени двойки — нужна битовая маска).
    void set_hash_mb(int mb);
    // UCI setoption Threads: число потоков Lazy SMP.
    void set_threads(int n);

private:
    static constexpr int16_t EVAL_NONE = -32000;
    enum TTFlag : uint8_t { TT_NONE = 0, TT_EXACT = 1, TT_LOWER = 2, TT_UPPER = 3 };
    struct TTEntry {
        uint64_t key = 0;
        Move best;
        int16_t score = 0;
        int16_t eval = EVAL_NONE;
        uint8_t depth = 0;
        uint8_t flag = TT_NONE;
        uint8_t age = 0;
    };

    // === Общее между потоками (TT + тайминг + конфиг). Во время поиска эти
    // поля только читаются (кроме записей в tt[], где гонки приняты осознанно
    // — стандартный приём Lazy SMP; торн-рид даёт лишь субоптимальный порядок
    // ходов, исполняются только легальные ходы из генератора). ===
    std::vector<TTEntry> tt;
    // Continuation history (1-ply): score хода (piece-to) в контексте предыдущего
    // хода (piece-to). Хранится в пуле по одному на поток (индекс td.id), вне
    // ThreadData — чтобы не копировать 2МБ при создании хелперов. Персистит между
    // ходами (как history), клампится формулой обновления.
    struct ContHist { int16_t v[1024][1024]; };  // [prev piece*64+to][cur piece*64+to]
    std::vector<std::unique_ptr<ContHist>> cont_pool;
    static constexpr int TT_DEFAULT_ENTRIES = 1 << 21; // ~2M записей (~48МБ)
    size_t tt_mask = TT_DEFAULT_ENTRIES - 1;
    uint8_t tt_age = 0;
    std::chrono::steady_clock::time_point start_time;
    int64_t time_budget_ms = 0;
    int num_threads = 1;
    SearchLimits limits;

    // Персистентный главный поток (несёт history/counter между ходами — как
    // старый одно-поточный Searcher; нужно для детерминизма bench).
    ThreadData main_td;
    // Указатель на хелперов (живёт во время search) — для агрегатного счётчика
    // узлов в info-строке. Чтение гоночное, но это лишь отображение.
    std::vector<ThreadData>* helpers_ptr = nullptr;

    void iterative_deepening(ThreadData& td, bool is_main);
    bool time_up(ThreadData& td);
    int negamax(ThreadData& td, int depth, int ply, int alpha, int beta, Move excluded = Move{});
    int quiesce(ThreadData& td, int alpha, int beta, int ply);
    void score_moves(ThreadData& td, MoveList& moves, const Move& tt_move, int ply, const Move& counter);
    void pick_move(MoveList& moves, int start);
    int see(const Position& p, const Move& m);
};

} // namespace chess
