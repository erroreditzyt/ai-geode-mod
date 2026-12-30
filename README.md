# Auto Clear

A Geode mod for Geometry Dash 2.2091 (Windows) that scans a level, works out the clicks and plays it.

## Use it

1. Open any classic (not platformer) level.
2. Press **F6**, or pause and press **Auto Clear**.
3. Wait while it learns. The screen moves very fast; the text in the corner shows how far it is.
4. When it has a full run it checks it once, then plays it from 0% at normal speed.

Press F6 again to stop. Finished runs are saved, so the next time it plays that level right away.

## How it works

| Step | What happens |
| --- | --- |
| Scan | Reads every spike, block, orb, pad and portal, and lists the gamemodes in order. |
| Learn | Plays the level with GD's own physics, one tick (1/240 s) at a time. After a death it goes back a bit and tries other clicks there. Ship, wave, UFO and swing steer toward the gaps found by the scan. |
| Check | Replays the full run from 0%. If it dies, it keeps the good part and goes on learning. |
| Play | Plays the run at normal speed. |

## Safe mode

Safe mode is always on. Once you start the bot, nothing in that level counts (stars, percent, attempts, jumps, leaderboards) until you leave the level and open it again.

## Limits

- No platformer levels.
- Two-player levels: both players get the same clicks.
- Very hard levels can take very long, or never finish.
- Levels with random triggers can fail the check. Try **Exact Mode** in the settings.

## Build it

Push to GitHub, open the **Actions** tab, and download **Build Output** from the newest run. Unzip it and put the `.geode` file in Geometry Dash's `geode/mods` folder.

To test only the solver (no Geometry Dash needed):

```
g++ -std=c++23 -O2 -Isrc tests/solver_test.cpp src/Solver.cpp -o solver_test && ./solver_test
```

## Files

- `src/LevelMap.hpp`: what the scan found
- `src/Solver.cpp`: decides which clicks to try
- `src/Bot.cpp`: connects the solver to the game
- `src/main.cpp`: hooks and safe mode
