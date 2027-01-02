# 1.16.1
- Fixed mini cube: it thought the ground was lower than it is, so it planned jumps wrong after being mini

# 1.16.0
- Thinks ahead as robot and spider now, instead of guessing: it learns how long a robot jump can be held, and knows that a spider jumps to the nearest block on the other side
- Much fewer tries in robot parts

# 1.15.0
- Fixed loading the wrong checkpoint: GD's automatic checkpoints got in between the bot's, so it could start hundreds of units away from where it should
- Safer jumps: prefers clicks that also work a tick or two earlier and later, instead of jumping at the very last moment
- Plays a run again without any change before deciding that it is broken

# 1.14.0
- Fixed repairing the same spot hundreds of times: a fix that keeps failing from 0% is now looked for from 0%, not from a checkpoint
- Repairing the same spot again looks further back each time
- Keeps the newest fix as its guide instead of the old broken part
- Notices checkpoints that load too far forward or back, not only too high or low

# 1.13.0
- Fixed throwing away good checkpoints because they were compared with an old path, which made it start from 0% again and again
- Lines up its clicks when a checkpoint comes back at another tick
- No more guessing at a new speed: it uses what it learned at other speeds, and always knows how a wave moves
- Only gives up part of a run when it breaks at the same spot twice
- After fixing a spot it remembers how hard the hardest part was, instead of starting over there

# 1.12.0
- Knows which way to go: flying past a gamemode portal counts as the wrong way, however long it survives there
- Prefers orbs, pads and portals, and stays near the level instead of flying off above or below it
- If a portal turns out to be only for show, it stops asking for it after a while

# 1.11.0
- Calmer clicks: new Target CPS setting. It only clicks faster where it finds no other way
- Shows the highest CPS of the run when it finds one

# 1.10.0
- Fixed starting every try from 0% forever when the best run turned out to be wrong
- One bad checkpoint no longer throws away all the others
- Slopes: learns how every gamemode slides on them, leaves them and jumps from them
- Plans through gravity, size and gamemode portals instead of stopping there
- Fixed thinking there is a way through when it only lives a little longer

# 1.9.1
- Fixed getting stuck forever at a hard part when remembered paths did not work again
- Fixed planning falls and climbs that were too slow, mostly in ship, UFO and swing
- Learns by itself if a click in ship or wave only works one tick later
- Looks much further ahead now and then, to avoid dead ends
- New Copy Report button in the pause menu while it is learning, to find out why it is stuck

# 1.9.0
- Sees real shapes: saws are round, slopes are triangles and turned spikes are tilted. Before, they were all boxes, which closed gaps that are open. Helps most in wave
- Takes a much finer look in tight spots
- If it touches something and lives, it remembers that this is less dangerous than it looks

# 1.8.0
- Learns what every orb and jump pad does, and plans with them
- When it can see that there is no way out, it goes further back right away instead of trying the same spot again
- The corner text shows the version and whether it is thinking ahead or guessing

# 1.7.0
- Common sense: the bot learns how high it jumps and how fast it climbs, then looks ahead and picks clicks that get through instead of guessing
- No more falling from 85% back to 50%: when a run breaks, only the broken spot is fixed and the rest is kept as a guide
- Fixed getting stuck forever on a "best run" that only worked from a checkpoint
- Fixed trying the same small spot again and again without going further back
- Puts the player right when a checkpoint loads slightly wrong
- Stopping the bot while the level is being won no longer restarts the level
- Moving objects are aimed at more precisely

# 1.6.0
- Moving objects: the bot follows them live and aims for where they will be
- Objects that triggers switch on, off or scale are followed too

# 1.5.0
- Dual sections: the bot now watches both players
- Robot, spider and dual are part of the tests

# 1.4.0
- Macros now line up with other bots: clicks are on whole ticks (240 a second) and use the game's own tick numbers
- New Macro Offset setting for bots that count one tick differently
- Older saves still load, but are checked again first

# 1.3.0
- Much better at hard parts: remembers many different paths instead of only the best one
- The corner text shows the best percent and when it is at a hard part

# 1.2.0
- Remembers what it learned on levels it has not beaten yet
- Get Macro saves the run as a .gdr2 file
- Play or delete the saved run from the pause menu

# 1.0.0
- First version
