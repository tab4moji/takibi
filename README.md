<div align="center">

# 🔥 TAKIBI

**Feed a fire, right in your terminal.**

A physically simulated campfire in full color, played with your mouse.<br>
*Takibi* (焚き火) is Japanese for "campfire".

<img src="docs/takibi.webp" width="640" alt="A log being added to a burning campfire">

**English** · [日本語](README.ja.md)

</div>

---

Every log burns differently, and every part of a log burns differently too.
Steam rises where the heat reaches it, gas jets out of the cracks and catches fire, the wood chars black,
glows as embers, then snaps where it has worn thin and crumbles. Nothing is a canned animation, so no two fires are the same.

<table>
<tr>
<td width="50%"><img src="docs/ignite.png" alt="Stacked wood catching fire, with smoke rising"><br><b>Ignition</b> — kindling first, and plenty of smoke</td>
<td width="50%"><img src="docs/flame.png" alt="Tall flames"><br><b>Flames</b> — gas from the wood burning in the air</td>
</tr>
<tr>
<td><img src="docs/embers.png" alt="Logs glowing red all over"><br><b>Embers</b> — the gas is gone and the charcoal glows</td>
<td><img src="docs/thermal.png" alt="Temperature shown as colors"><br><b>Heat view</b> — press <code>t</code></td>
</tr>
</table>

## Getting started

All you need is Linux, `g++` (C++20) and `make`. There are no library dependencies.

```bash
make
./takibi           # light the fire
./takibi --auto    # logs are added for you, for nights when you just want to watch
```

Use a terminal with truecolor and mouse support. The bigger the window, the better it looks.

## How to play

You start out holding the **tongs**. Grab a log and move it around.

<p align="center"><img src="docs/screenshot.png" width="720" alt="The full screen: a burning campfire, with tool buttons and a status line for the wood under the cursor along the bottom"></p>

| Mouse | |
|---|---|
| Left button | Use the selected tool. Wood stays in your hand while you hold the button and drops when you let go (swing to throw) |
| Right button | Blow on the fire, whichever tool you are holding |
| Wheel | Change the angle of the wood |
| Hover over wood | See the temperature at that spot, plus how much is left, charring and moisture |

| Tool | |
|---|---|
| `1` Log | The heart of the fire. Takes a while to catch |
| `2` Stick | Kindling that burns right away |
| `3` Green log | Full of moisture, with lots of steam and white smoke |
| `4` Tongs | Grab and move wood. Hard hits throw sparks and snap weakened logs |
| `5` Ignite | Light a flame at the cursor |
| `6` Blow | Send air to the base of the fire |
| `7` Water | Put the fire out |

| Key | |
|---|---|
| `←` `→` | Wind |
| `a` / `s` | Feed the fire automatically / fast-forward |
| `t` / `h` | Heat view / help |
| `space` / `r` / `q` | Pause / restart / quit |

### Keeping the fire alive

- **Never burn just one log.** Logs keep each other hot with the heat they radiate. Pull them apart and the fire dies down.
- **Leave gaps.** Without air, nothing burns.
- **Fading? Add sticks.** Lay them on the embers and blow, and the flames come back.

## Languages

TAKIBI picks its language from `LC_ALL`, then `LC_MESSAGES`, then `LANG`, and falls back to English.
You can also choose one directly, as in `--lang ja`.

English `en` · 日本語 `ja` · 简体中文 `zh` · 繁體中文 `zh_TW` · 한국어 `ko` · Español `es` · Français `fr` ·
Deutsch `de` · Português `pt` · Italiano `it` · Русский `ru`

## Using tmux

If you see bands of color, tmux is reducing the picture to 256 colors. Add this to `~/.tmux.conf` and reattach:

```tmux
set -as terminal-features ',*:RGB'
set -g mouse on
```

## How the fire works

```mermaid
flowchart LR
    A[Wood] -->|100°C: water boils off| B[Steam]
    A -->|190°C and up: pyrolysis| C[Flammable gas]
    A -->|what the gas leaves behind| D[Charcoal]
    C -->|enough heat and oxygen| E[Flames]
    C -->|cools down| F[White smoke]
    D -->|surface burns| G[Embers]
    G --> H[Ash]
    E -.->|radiant heat| A
    G -.->|radiant heat| A
```

- **Wood** — Every pixel has its own temperature, moisture, volatiles, charcoal and ash. Gas travels along the grain and escapes through cracks and cut ends.
- **Flames and smoke** — Gas and oxygen mix in moving air and burn only where it is hot enough. That is why smoke itself can catch fire.
- **Radiant heat** — Flames and embers heat the wood around them. The same calculation lights the scene.
- **Crumbling** — Each log is a rigid body that gets lighter and thinner as it burns. It snaps at its weak points, and the pieces become a bed of embers.

## How it stays fast

On a 160×50 character screen, simulating and drawing one frame takes about 2 ms (measured on the development machine), well within the 33 ms available at 30 fps.

- **Pack** — The seven values in each cell are packed into 128 bits and interpolated together, about 1.5 to 1.75 times faster than a straightforward version.
- **Split** — Cells in the pressure solver are regrouped by checkerboard color, which removes the branches. About 3.5 times faster.
- **Tile** — The grid is always a multiple of 16 wide and 8 high, and tiles where nothing is happening skip the combustion step.
- **Send less** — Both colors of a character are compared at once as a single 64-bit integer, and only characters that changed go to the terminal.

Run `./takibi --bench --size 160 50` to measure it on your machine (the output is in Japanese).

## Source

| File | |
|---|---|
| `src/world.hpp` | The simulation as a whole: burning wood, rigid bodies, embers, tools |
| `src/fluid.hpp` | Air flow and gas combustion |
| `src/wood.hpp` | Log data and shape |
| `src/render.hpp` | Color and light |
| `src/term.hpp` | Terminal output and mouse input |
| `src/lang.hpp` | Text for each language |
| `src/swar.hpp` | Helpers for computing on values packed into integer registers |
| `src/main.cpp` | Controls and on-screen interface |
