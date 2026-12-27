# 2P & vs Computer Chess (C++ / SFML)

A desktop chess game built with C++17 and SFML 2.6.0 featuring complete FIDE chess rules, a built-in AI opponent, smooth animations, clocks, PGN export, and multiple board themes.

## Features
- **Two Game Modes:**
  - **2 Player Mode** (pass & play on the same screen)
  - **vs Computer** (`White`, `Black`, or `Random`; `Easy`, `Medium`, or `Hard`)
- **Complete Chess Rules:**
  - Legal move enforcement (checks, double checks, pins)
  - Castling (kingside & queenside, all legality checks & rook-capture rights clearing)
  - En passant (including legal-only Zobrist hashing)
  - Pawn promotion picker (`Q`, `R`, `B`, `N`)
  - Checkmate, stalemate, 50-move rule, threefold repetition, insufficient material, resignation, and timeout (with FIDE timeout-vs-insufficient-material draw handling)
- **Built-in Chess AI (`chess_engine.hpp`):**
  - Negamax with alpha-beta pruning, quiescence search, check extensions, tapered piece-square evaluation
  - Zobrist **transposition table** & curated **opening book**
  - Async search with sound-aware pacing so moves and audio never overlap
- **Quality-of-Life & UI:**
  - Dedicated full Menu Screen & resizable window (`WM_GETMINMAXINFO` min size)
  - 4 Board Themes: `Wood`, `Walnut`, `Green`, `Slate`
  - Time controls: `Untimed`, `3+2`, `5+0`, `10+0`
  - Toggleable live **Evaluation Bar**
  - Clickable **SAN Move History** with scrollbar & move replay
  - Captured pieces tray & material advantage badge
  - Smooth sliding animations (castling, en passant, undo, invalid-drop snap-back) & capture fade-outs
  - **Hint** arrow, **right-click** square highlights & **right-drag** arrows (`Shift` for red)
  - Procedural wooden sound effects (`winmm.dll`, zero extra `.wav`/DLL dependencies)
  - One-click **Copy PGN** & save `.pgn` files to `saved_games/`
  - Exe-relative asset loading (`images/` located beside `chess.exe`)

## Controls
| Action | Control |
|---|---|
| Move piece | Drag & drop or click source & destination |
| Annotate board | Right-click square / Right-drag arrow (`Shift` = red) |
| Undo move | `Z` / `Backspace` / **Undo** button |
| Request hint | `H` / **Hint** button |
| Flip board | `F` / **Flip** button |
| Cycle board theme | `T` / **Theme** button |
| Toggle eval bar | `E` / **Eval** button |
| Copy PGN | `P` / **PGN** button |
| Save PGN file | `Ctrl+S` |
| Replay moves | Click a move in the list, or `Left`/`Right`/`Home`/`End` |
| Toggle sound | `S` / **Sound** button |
| New game | `R` / **New** button |
| Menu / Cancel | `M` / `Esc` |

## Building (MinGW-w64 / WinLibs GCC 13.1.0 MSVCRT + SFML 2.6.0)
```powershell
& "C:\sfml\mingw64\bin\g++.exe" -std=c++17 -O2 -Wall -Wextra -DSFML_STATIC "sfml first project.cpp" `
  -I"C:\sfml\SFML-2.6.0\include" -I"." `
  -L"C:\sfml\SFML-2.6.0\lib" `
  -lsfml-graphics-s -lsfml-window-s -lsfml-system-s `
  -lopengl32 -lfreetype -lwinmm -lgdi32 -mwindows -static -o chess.exe
```

You can also open `sfml first project.sln` in Visual Studio 2022 (`x64`, `Debug` or `Release`, with SFML 2.6.0 installed at `C:\sfml\SFML-2.6.0`).
