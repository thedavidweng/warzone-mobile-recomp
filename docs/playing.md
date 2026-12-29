# Playing

This guide covers version 4.5.2. Start the game with `run/launch.sh` (on Windows, `run\launch.bat`) in your build folder and wait for the lobby.

- [Start a match](#start-a-match)
- [Keys](#keys)
- [Settings](#settings)
- [Downloads](#downloads)
- [Start matches from the command line](#start-matches-from-the-command-line)

## Start a match

Press `F10` and open the **Play** tab. Pick a map, mode, number of bots and difficulty, then select **Launch match**. **Return to lobby** ends the current match.

You can use the mouse or the arrow keys. `F10` or `Esc` closes the menu.

With a controller on macOS or Linux, press View and Menu together to open or close the menu. The D-pad or left stick moves, A selects, B closes the menu, and LB and RB change the tab.

| Maps | Modes |
| --- | --- |
| Nuketown, Crash, Shipment, Hardhat, Downtown | Team Deathmatch, Domination, Hardpoint, Kill Confirmed, Search and Destroy, Frontline, Survival |
| Verdansk, Rebirth Island | Battle Royale, Resurgence, Mini Royale, Buyback, Plunder, Arms Race. On Rebirth Island, Battle Royale uses the Resurgence rules |

In Survival, you earn cash for kills and cleared waves. Press `B` to open the buy station.

## Keys

| Key | Action |
| --- | --- |
| `W` `A` `S` `D` or arrow keys | Move |
| Mouse | Look |
| Left button | Fire |
| Right button | Aim |
| `Space` | Jump |
| `C` or `Ctrl` | Crouch |
| `Shift` | Sprint |
| `R` | Reload |
| `E`, `1`, `2` or mouse wheel | Switch weapon |
| `Q` or mouse button 4 | Tactical equipment |
| `G` or mouse button 5 | Lethal equipment |
| `V`, `F` or middle button | Melee |
| `Tab` or `M` | Map |
| `T`, `B`, `Z`, `X` | D-pad up, down, left, right |
| `Esc` | Pause menu |
| Hold `Alt` | Free the mouse cursor |

These keys belong to the desktop version:

| Key | Action |
| --- | --- |
| `F10` | Menu with Graphics, Play and LAN tabs |
| `Shift+F12` | Performance display: FPS, frame times, CPU, memory, resolution |
| `F6`, `F7`, `F8` | Start Team Deathmatch on Nuketown, Crash or Shipment |
| `F9` | Third-person camera |
| `F11` | Fullscreen |
| `B` | Buy station, in Survival |

To change the first table's keys, add a `[keybinds]` section to the settings file. Each action takes up to five keys:

```ini
[keybinds]
jump=Space,Mouse4
melee=V
```

Actions: `move_forward`, `move_back`, `move_left`, `move_right`, `fire`, `aim`, `jump`, `crouch`, `sprint`, `reload`, `switch_weapon`, `tactical`, `lethal`, `melee`, `menu`, `map`, `dpad_up`, `dpad_down`, `dpad_left`, `dpad_right`, `free_mouse`.

Controllers are detected automatically and use the game's own button layout.

## Settings

The **Graphics** tab in the `F10` menu saves changes to `wzm_settings.ini` in the `run` folder. Most apply immediately. V-sync changes after a restart. You can also edit that file. Lines starting with `;` or `#` are comments.

### Graphics

```ini
[graphics]
preset=balanced
render_scale=100
fps_limit=0
fov=90
upscaler=fsr1
fsr_upscale=auto
vsync=1
```

| Setting | Values |
| --- | --- |
| `preset` | `native60` turns off costly effects, `balanced` is the default, `ultra` turns everything on |
| `render_scale` | Percent of the window resolution |
| `fps_limit` | Maximum frame rate, 20 to 1000. `0` sets no limit of its own |
| `fov` | 60 to 120 |
| `anisotropy` | Up to 16. By default it follows the preset: 4, 8 or 16 |
| `upscaler` | `fsr1` or `linear` |
| `fsr_upscale` | `auto` skips FSR 1 when rendering at or near native resolution. `0` is off, `1` is always on |
| `fsr_sharpness` | 0 to 2. Lower is sharper. The default is 0.25 |
| `vsync` | `0` or `1` |

All presets render at native resolution. For a steady 60 FPS on a MacBook Air, set `fps_limit=60`, `render_scale=60` and `upscaler=fsr1`. If it still drops, because the computer is hot or other programs are busy, use `render_scale=50`.

Below 100% render scale, **Anti-aliasing** defaults to SGSR 2 in every preset except `native60`. It builds each picture from several frames. Edges are much cleaner than without it, for a few frames per second. For the highest frame rate, set it to **Off**. [Performance](performance.md) has the measurements.

### Mouse

```ini
[input]
mouse_sensitivity=1.0
mouse_ads_scale=0.6
invert_y=0
aim_toggle=0
```

`mouse_ads_scale` is the sensitivity while aiming. With `aim_toggle=1` you press the aim button once instead of holding it.

### Game

| Section | Setting | Effect |
| --- | --- | --- |
| `[game]` | `hud_style` | `console` (default) hides the touch controls, `mobile` shows them |
| `[game]` | `cam3p` | `1` for the third-person camera |
| `[bots]` | `humanlike` | `1` (default) makes bots strafe, burst-fire and aim more smoothly. `0` restores the game's own bot behavior |
| `[audio]` | `enabled`, `volume` | Sound on or off, volume from 0 to 100 |
| `[display]` | `width`, `height`, `mode` | Window size, and `windowed` or `borderless` |

## Downloads

If a texture or model file is not in your local copy, the game downloads it once from the official content server and saves it to `cdn_cache/`. This needs `curl` or `wget`. To turn it off:

```ini
[network]
cdn_fill=0
```

With downloads off, missing files show up as low-detail textures or models. [Game content](building.md#game-content) explains how to get everything in advance.

## Start matches from the command line

Set `WZM_AUTO_PLAY` to `map:mode:enemies:allies:difficulty` to go straight into a match:

```sh
WZM_AUTO_PLAY=nuketown:tdm:5:2:2 ./launch.sh
WZM_AUTO_PLAY=verdansk:br:12:1:2 ./launch.sh
```

| Part | Values |
| --- | --- |
| Map | `nuketown`, `crash`, `shipment`, `hardhat`, `downtown`, `rebirth`, `verdansk` |
| Mode | `tdm`, `domination`, `hardpoint`, `kc`, `sd`, `frontline`, `survival`, `br`, `resurgence`, `mini`, `buyback`, `plunder`, `arms_race` |
| Difficulty | `0` Recruit, `1` Regular, `2` Hardened, `3` Veteran |

While the game is running, write the same values, separated by spaces, to `wzm_play.flag` in the `run` folder to change the match. The game returns to the lobby and starts the new match from there. Write `lobby` to stay in the lobby.

```sh
echo "crash domination 5 5 1" > wzm_play.flag
```
