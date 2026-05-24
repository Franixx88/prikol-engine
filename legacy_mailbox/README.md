# PrikolEngine

Самописный шахматный движок на C++ + веб-интерфейс.

## Что внутри

- **engine/** — движок: mailbox 8×8, legal move generation, Zobrist-хэш, negamax + alpha-beta, iterative deepening, transposition table (~1M записей), quiescence search, MVV-LVA, killer moves, history heuristic, базовый PST eval. Говорит по UCI.
- **web/server.js** — Node-мост: статический HTTP + WebSocket, спавнит движок и проксирует stdin/stdout.
- **web/index.html** — SVG-доска, перетаскивание не нужно: клик-клик. `chess.js` с CDN используется **только** для отрисовки и валидации ходов в UI (сам движок — наш C++).

## Сборка и запуск

```sh
cd ~/Документы/chess-engine
make
node web/server.js
# открыть http://localhost:8080
```

## Опционально: подключить к GUI (Arena, CuteChess, lichess-bot)

`./engine_bin` — UCI-совместимый бинарь. Подсунь его в любой GUI как движок.

```sh
printf "uci\nposition startpos\ngo movetime 3000\nquit\n" | ./engine_bin
```

## Силы и слабости

Уровень — около 2500–2800 на blitz.