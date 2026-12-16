# Snake Wars — Team 20 (EELU Computer Graphics)

Pure C++ / OpenGL (`glut32` only) implementation of **Snake Wars** (Idea 20 + 16 Dec requirements), featuring separated **2D** and **2D + 3D Bonus** builds and WinMM voice-over audio.

## Files Included
- `snake_wars_2d.cpp` — Pure 2D version (all Idea 20 features + round move-replay)
- `snake_wars_2d_3d.cpp` — 3D Bonus version (`glutSolidCube` snake cells, `glutSolidSphere` apples, X/Z movement, tilted `gluLookAt` camera, 2D HUD overlay)
- `Snake_Wars_Brief_Arabic.pdf` — Egyptian Arabic project brief & TA defense guide
- `snake_wars_presentation.html` — Interactive presentation deck
- `vo_round_start.wav`, `vo_star.wav`, `vo_shield.wav`, `vo_speed.wav`, `vo_reverse.wav`, `vo_win.wav` — Arcade announcer voice-overs (`winmm.lib`)

## Controls
- **Player 1 (Green):** `Arrow Keys` (2-move input queue, no 180° reversal)
- **Player 2 (Blue):** `W A S D` (or AI when AI mode is active)
- **Game Mode (`1` / `2` / `3`):**
  - `1`: 1P vs AI
  - `2`: 2P Local (Arrows vs WASD)
  - `3`: 3-Snake Free-For-All (1 Human + 2 AI)
- **AI Difficulty (`A`):** Cycles Level 1 (Random safe moves) → Level 2 (BFS to food) → Level 3 (BFS + flood-fill survival check)
- **Maps (`M`):** Cycles 3 preset obstacle maps + **Map 4 (Random obstacles validated by flood fill so every free cell is reachable)**
- **Replay (`V`):** Replays the last completed round from recorded moves (in `snake_wars_2d.cpp`)
- **Pause (`P`)** / **Restart (`R`)**

## Implemented Idea 20 Features
- 30×30 grid, first to 5 rounds wins, top HUD with scores, round wins, active power-up timers, and best score
- 2 red apples (+1 length) + spinning yellow star (+3 length) spawning only on free, reachable cells
- Fixed tick with speed scaling by length + smooth visual interpolation between ticks
- Pair of portals connecting opposite sides
- Timed power-ups: Speed Boost, Shield (survive 1 collision), Ghost (pass through snake bodies for 3s), Reverse Controls (opponent)
- Animated eyes + flicking tongue on each snake head, sad face on death, 15-particle `GL_POINTS` eating bursts, 3-frame collision screen-shake
- Per-round statistics (length, apples, power-ups used) + Game-Over / Win results summary

## Build Instructions (Windows / Visual Studio)
1. Create an Empty C++ Project in Visual Studio (x86 / Win32).
2. Place `glut32.lib` / `glut.h` in your include/lib paths and `glut32.dll` next to the `.exe` (alongside the `vo_*.wav` files).
3. Add either `snake_wars_2d.cpp` OR `snake_wars_2d_3d.cpp` (compile separately).
4. `#pragma comment(lib, ...)` automatically links `opengl32.lib`, `glu32.lib`, `glut32.lib`, and `winmm.lib`.
