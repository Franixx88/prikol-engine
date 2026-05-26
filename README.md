# PrikolEngine ♛

Самописный UCI-шахматный движок на C++ с нуля. Без форков. С веб-интерфейсом, lichess-ботом, обученной NNUE и неоправданно подробной историей улучшений.

**Финальная сила 0.2**: ~2750–2800 Эло (по матчам против Stockfish с UCI_LimitStrength + анализу ACPL полной силой SF).
**Финальная сила NEXT 0.2**: ~2800–2820 Эло (CCRL-прогноз; +134 Эло в self-play против 0.2 baseline, +58 Эло над Stockfish при тайм-гандикапе 1:100).

## NEXT 0.2 — что изменилось

Параллельный путь развития в папке `engine-next/`. Архитектура та же (768 → 256 → 1), но:

- **Score-blended метки в датасете** вместо чистого outcome — учим сетку на оценке движка с поиска, а не на исходе партии. LAMBDA=0.8, SCORE_SCALE=400 (Stockfish-trainer-style).
- **2.4 млн позиций** в тренировочном датасете (vs 394k в 0.2) — 40k партий self-play через `gen_dataset_parallel.py` с сохранением `r.info["score"]`.
- **Блендинг инвертирован: 80% NNUE + 20% HCE.** На h256 + 2.4М данных NNUE настолько сильнее, что HCE в роли мажоритарного сигнала тянул движок вниз. У старой 256-сетки на 302k было наоборот.
- **AVX2 в NNUE-инференсе** (`engine-next/nnue.cpp`) — bit-exact с прежним скалярным.
- **Inline slider attacks** (`engine-next/attacks.h`) — было 27% CPU в out-of-line вызовах, после инлайнинга +15% NPS.

Сборка: `make engine_next_bin`. Архив сеток разных архитектур и эпох — в `engine-next/nnue_weights_40k_h*.h` и `engine-next/nnue_weights_scored*.h`.

```text
$ printf "uci\nposition startpos\ngo movetime 1000\nquit\n" | ./engine_bin
id name PrikolEngine BB 0.2
info depth 15 score cp 50 nodes 882424 time 1071 pv e2e4
bestmove e2e4
```

---

## Как запустить

### Сборка

```sh
make                    # собирает engine_bin
make tuner              # отдельный тюнер для Texel
make engine/perft_divide.o   # perft-инструмент для отладки movegen
```

Требования: `g++` с поддержкой C++17, CPU с **BMI2** (PEXT bitboards для слайдеров).

### Веб-интерфейс «играть против движка»

```sh
node web/server.js
# → http://localhost:8080
```

В браузере получишь SVG-доску, клик–клик-движение, выбор стороны и времени на ход. Подсветка ходов, подсказки легальных ходов. Сервер на чистом Node без зависимостей - спавнит `engine_bin` и проксирует UCI через WebSocket.

### Live-визуализация матчей

```sh
node web/server.js
# в другом терминале:
.venv/bin/python gauntlet.py 2700 12 500          # Prikol vs Stockfish@2700
.venv/bin/python ab_match.py 16 300               # Prikol BB vs Prikol mailbox
.venv/bin/python showcase_ultra.py 5000           # ULTRA-матч vs полная сила SF
```

Открой `http://localhost:8080/match.html` — увидишь живую доску с подсветкой ходов, счётом, оценкой Эло, прогресс-баром и логом партий.

### Lichess-бот

Сам клиент `lichess-bot` - внешний проект, его нужно склонировать отдельно:

```sh
git clone https://github.com/lichess-bot-devs/lichess-bot.git
.venv/bin/pip install -r lichess-bot/requirements.txt
```

Затем скопируй пример конфига и подставь свой `bot:play` токен (создаётся на свежем lichess-аккаунте: <https://lichess.org/account/oauth/token>):

```sh
cp configs/lichess_bot_bb.yml.example lichess-bot/config_bb.yml
# отредактируй token: "<your_token>" в файле
.venv/bin/python lichess-bot/lichess-bot.py --config lichess-bot/config_bb.yml -u   # один раз: апгрейд аккаунта в BOT
.venv/bin/python lichess-bot/lichess-bot.py --config lichess-bot/config_bb.yml      # дальше — просто запуск
```

Бот принимает вызовы от людей и от других ботов в режимах blitz/rapid/classical/correspondence.

Апгрейд аккаунта в BOT **необратим** - после него аккаунт больше не сможет играть рейтинговые партии как обычный игрок. Делай только на новом, нигде не игравшем аккаунте.

---

## Архитектура

### Движок (C++)

| Файл | Содержимое |
|------|-----------|
| `engine/types.h` | базовые типы: `Square`, `Piece`, `Move`, цвета, флаги ходов |
| `engine/bitboard.h` | 64-битные битборды, направленные сдвиги, file/rank-маски |
| `engine/attacks.{h,cpp}` | предвычисленные таблицы атак для коня/короля/пешек; **PEXT bitboards** для ладьи и слона |
| `engine/position.{h,cpp}` | позиция, make/unmake/null-move, Zobrist, FEN-парсер, аккумулятор NNUE |
| `engine/movegen.{h,cpp}` | bitboard-генерация ходов, perft |
| `engine/eval.{h,cpp}` | материал + tapered PST (mg/eg), мобильность, king safety v2, threats, knight outposts, rook on 7th, проходные/изолированные/связанные пешки, бонус пары слонов, **pawn hash cache** |
| `engine/search.{h,cpp}` | iterative deepening, alpha-beta + PVS, **null-move pruning**, **LMR**, **LMP**, **futility pruning**, **reverse futility**, **singular extensions**, **IID**, **aspiration windows**, **SEE**, killers/history/counter-moves, **TT с aging** |
| `engine/nnue.{h,cpp}` | inference NNUE: инкрементальный аккумулятор 256 нейронов, квантизация int16 |
| `engine/uci.cpp` | UCI-протокол + команда `perft` |

**~2400 строк авторского C++** (плюс 800 строк сгенерированных NNUE-весов).

### Python-инструменты

| Файл | Что делает |
|------|-----------|
| `scripts/build_book.py` | собирает polyglot-книгу из захардкоженных дебютных линий |
| `scripts/gen_dataset_parallel.py` | параллельная (multiprocessing) генерация датасета: самоигра движка, экстракция тихих позиций с метками исхода |
| `scripts/train_nnue.py` | тренировка NNUE на PyTorch (CPU/CUDA), экспорт квантизованных весов в C-header |
| `gauntlet.py` | матчи против Stockfish с UCI_LimitStrength или Skill Level |
| `ab_match.py` | A/B матчи между двумя версиями движка |
| `showcase_ultra.py` | парадная партия против полной силы SF с сохранением PGN |
| `match_state.py` | общий модуль live-стейта для веб-визуализации |
| `analyze_showcase.py` | независимая оценка силы по ACPL через анализ Stockfish |

### Веб

- `web/index.html` - UI «человек vs движок», SVG-доска с подсветкой ходов
- `web/match.html` - live-визуализация матчей
- `web/server.js` - Node HTTP + WebSocket (без зависимостей, рукописный RFC6455-фрейминг)

---

## Путь к 2800 Эло

Хронология улучшений и измеренный (или оценочный) прирост:

| # | Что добавлено | Эло после |
|---|---|---|
| 0 | Чистый mailbox, naive negamax | ~1500 |
| 1 | Alpha-beta + iterative deepening | ~1800 |
| 2 | Transposition table + Zobrist | ~1950 |
| 3 | Quiescence search + MVV-LVA | ~2150 |
| 4 | LMR + null-move + killers + history | ~2400 |
| 5 | Aspiration windows + PVS + reverse futility | ~2500 |
| 6 | Tapered eval + PST mg/eg + mobility | ~2650 |
| 7 | King safety + структура пешек + проходные + bishop pair | ~2700 (mailbox) |
| 8 | **Bitboards (PEXT)** | ~2700 (×3 NPS) |
| 9 | SEE, counter-moves, eval cache в TT, LMP, futility v2 | ~2730 |
| 10 | Singular extensions, IID, pawn hash, threats, king safety v2 | ~2750 |
| 11 | Texel tuning (22 параметра, 14k позиций) | ~2760 |
| 12 | **NNUE blend 20/80** (mini-MLP 768→256→1 на 394k self-play позициях, GPU-обученный) | **~2800** |

«Шёлковая стена» дальнейшего роста — нужны **HalfKP** + миллионы позиций + дни тренировки на нормальной видеокарте.

---

## Что НЕ форкнуто

Шахматный движок написан **с нуля**. Никакой код не списан со Stockfish, Komodo, Lc0, etc.

Из внешнего использовалось только:
- [`chess.js`](https://github.com/jhlywa/chess.js) (UMD-сборка 0.13.4) — **только для UI**, валидация ходов и парсинг FEN на странице
- [`python-chess`](https://github.com/niklasf/python-chess) — для генерации датасета, A/B-матчей и анализа ACPL
- [`lichess-bot`](https://github.com/lichess-bot-devs/lichess-bot) — клиент для подключения движка к lichess
- [PyTorch](https://pytorch.org/) — тренировка NNUE
- Stockfish — как соперник для замеров и спарринг-партнёр

Алгоритмические идеи (alpha-beta, null-move, LMR, NNUE-архитектура и пр.) — общие для всей области шахматного программирования, описаны в десятках публичных источников ([Chess Programming Wiki](https://www.chessprogramming.org/) и т.д.).

---

## Структура репозитория

```text
chess-engine/
├── engine/                        # C++ исходники (bitboard-версия)
│   ├── *.h *.cpp
│   └── nnue_weights.h             # сгенерированные веса NNUE (256 hidden)
├── legacy_mailbox/                # архив исходной mailbox-версии
│   ├── engine/
│   ├── engine_bin
│   └── Makefile
├── scripts/                       # Python-тулинг
│   ├── build_book.py
│   ├── gen_dataset_parallel.py
│   └── train_nnue.py
├── web/                           # UI и сервер
│   ├── index.html                 # человек vs движок
│   ├── match.html                 # live-визуализация
│   ├── server.js                  # HTTP+WS бридж
│   └── chess.min.js               # внешняя зависимость для UI
├── configs/                       # примеры конфигов lichess-bot (без токенов)
│   ├── lichess_bot_bb.yml.example
│   └── lichess_bot_mb.yml.example
├── gauntlet.py                    # турнир против Stockfish
├── ab_match.py                    # парные матчи
├── showcase_ultra.py              # парадная партия
├── match_state.py                 # модуль live-state
├── Makefile
├── book.bin                       # сгенерированная polyglot-книга (262 позиции, 11 дебютов)
└── README.md
```

---

## Лицензия

MIT - делай что хочешь, ссылка приятна но не обязательна.

---

## Парадная партия

Финальный showcase 5000мс/ход против полной силы Stockfish: [`ultra_match_*.pgn`](ultra_match_20260525_022807.pgn)