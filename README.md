# Ape Escape 2 Recompiled (WIP)

Static recompilation of Ape Escape 2 (PS2, USA) to native PC using
[PS2Recomp](https://github.com/ran-j/PS2Recomp).

Contains no game data. You must supply your own legally dumped disc.

Status: playable at 60 fps with audio, movies and GPU rendering at a higher internal resolution; widescreen and
ultra-wide with the 2D (menus, text, HUD) kept at its original shape is in progress. See docs/LOG.md.

## Installing (players)

Download a release, unzip it where the game should live, run `Ape2Setup.exe` and choose your Ape Escape 2 (USA)
disc image. The setup checks the disc, unpacks it next to itself and makes shortcuts; afterwards it is the
launcher: Play, settings, save import from PCSX2 memory cards (`.ps2` or folder cards) and updates from this
repository's GitHub releases.

Building the setup: `cmake -S setup -B out/setup` then `cmake --build out/setup --config Release`.
A release zip: `tools\package_release.ps1 -Version v1.0.0` (needs the game and the setup built).

## Settings and keys

`ape2.ini` (next to where the game is started; written with the defaults on the first run):

| Setting | Values |
| --- | --- |
| `internal_resolution` | 1-8 (default 3) |
| `aspect` | `4:3` (original picture, side bars on a wide screen) or `16:9` (widescreen) |
| `widescreen_aspect` | shape of the widescreen picture: `16:9` (default), `21:9`, any `W:H`, or `monitor` |
| `fullscreen` | 0 or 1 |

| Key | |
| --- | --- |
| F6 | switch between 4:3 (side bars) and widescreen; saved to `ape2.ini` |
| F11 | borderless fullscreen; saved to `ape2.ini` |
| F3 | widescreen 2D fix on/off (off: the game's own stretched 16:9 2D) |
| F2 | screenshot (`shot_<n>.png`) |

The game's own Options screen setting (4:3 / 16:9) is the same setting as F6.

Ape Escape is copyright Sony Interactive Entertainment.

## License

This project's code is licensed under the GNU General Public License v3.0 (see [LICENSE](LICENSE)), the same as
[PS2Recomp](https://github.com/ran-j/PS2Recomp), which it builds on. The bundled fonts and libraries keep their own
licences (see [setup/THIRD_PARTY.txt](setup/THIRD_PARTY.txt)). No game data is included or licensed here.
