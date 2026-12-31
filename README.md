# Auto Clear

A Geode mod for Geometry Dash 2.2091 (Windows) that scans a level, works out the clicks and plays it.

## Use it

1. Open any classic (not platformer) level.
2. Press **F6**, or pause and press **Auto Clear**.
3. Wait while it learns. The screen moves very fast; the text in the corner shows how far it is.
4. When it has a full run it checks it once, then plays it from 0% at normal speed.

Press F6 again to stop.

## Saved runs

Everything is saved by itself. What the pause menu shows depends on the level:

| Level | Buttons |
| --- | --- |
| Never tried | **Auto Clear** |
| Not beaten yet | **Keep Learning** (goes on from where it was), **Delete** |
| Beaten | **Play Saved Run**, **Get Macro**, **Delete** |

F6 does the same as the first button. If the level gets updated, the old saves are not used.

**Get Macro** saves the run as a `.gdr2` file and opens its folder. Play it in the other bot at 240 TPS, in normal mode, with click between steps off. If it dies at the first jumps, change **Macro Offset** in the settings to 1 or -1 and get the macro again.

If it is stuck, pause while it is learning and press **Copy Report**. That copies a text that shows where it dies and what is there.

## Fewer clicks

**Target CPS** in the settings (15 by default) keeps the clicks calm. The bot only goes over it where it finds no other way, for example in a very tight wave. It counts for new runs: press **Delete** first to learn a level again with fewer clicks.

## How it works

| Step | What happens |
| --- | --- |
| Scan | Reads every spike, block, orb, pad and portal with its real shape (round saws, slopes, tilted spikes), and lists the gamemodes in order. |
| Learn | Plays the level with GD's own physics, one tick (1/240 s) at a time. It watches how high it jumps and how fast it climbs, then thinks about a second ahead and picks clicks that should get through (robot and spider still guess). Orbs, pads and slopes are learned for every gamemode on its own, and it plans through gravity, size and gamemode portals. It also checks that it is going the right way: gamemode portals have to be taken, and it prefers paths that use orbs, pads and portals. After a death it goes back a bit and tries something else there. In dual sections it watches both players. Moving objects are followed live, and it aims for where they will be. At a hard part it remembers many different heights and speeds and goes on from each of them. |
| Check | Replays the full run from 0%. If it dies, it fixes that spot and uses the rest of the old run as a guide. Checkpoints can load slightly wrong, so while learning it also starts from 0% now and then. |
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
g++ -std=c++23 -O2 -Isrc tests/solver_test.cpp src/Solver.cpp src/Planner.cpp -o solver_test && ./solver_test
```

## Files

- `src/LevelMap.hpp`: what the scan found
- `src/Solver.cpp`: decides which clicks to try
- `src/Planner.cpp`: learns how the player moves and looks ahead
- `src/Macro.hpp`: writes the `.gdr2` file
- `src/Bot.cpp`: connects the solver to the game
- `src/main.cpp`: hooks and safe mode
