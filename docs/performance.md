# Performance

All results are for version 4.5.2.22729281 on one computer: an Apple M3 with 8 CPU cores, 10 GPU cores and 16 GB of memory, without a fan. There are no measurements for other systems yet.

With `fps_limit=60`, `render_scale=60` and `upscaler=fsr1` this computer holds about 60 FPS in normal use. Five matches in a row on four maps, without breaks, averaged 58.1 to 59.9 FPS, not counting the first 25 seconds of each. After hours of full load it no longer does, see [Heat](#heat).

Other programs cost frames too. While macOS indexed files and other apps were busy, 60% scale averaged 51 to 59 FPS per match, with drops. `render_scale=45` then held 59.5 FPS, and no 5-second average fell below 58.

These single runs are from a slightly older build. They had `fps_limit=60` and started from a cool computer:

| Scene | Render scale | Median FPS | Average | Power per frame |
| --- | --- | --- | --- | --- |
| Nuketown, Team Deathmatch | 60% with `fsr1` | 60.0 | 57.9 | 238 mJ |
| Nuketown, Team Deathmatch | 60% with `linear` | 59.9 | 57.0 | 242 mJ |
| Nuketown, Team Deathmatch | 75% with `fsr1` | 59.5 | 56.5 | 298 mJ |
| Nuketown, Team Deathmatch | 100% | 41.7 | 43.8 | 396 mJ |
| Verdansk, battle royale | 60% with `linear` | 59.7 | 56.4 | not measured |

With `fps_limit=120` and 60% render scale, Nuketown reached a median of 83.7 FPS, average 79.5. Nuketown had 5 enemies and 2 allies and was recorded for 75 seconds. Verdansk had 12 enemies and 1 ally, and its values cover the 2 minutes 45 seconds until the match ended, with the player standing still after landing. The window was 2876x1616.

In the first 20 seconds of a match, expect about 40 FPS: the renderer then waits for each texture upload, because the lighting can otherwise be wrong for the whole match.

## Heat

A computer without a fan slows down when it gets warm, and the CPU and GPU share what is left. In every Nuketown run macOS reported thermal pressure by the end of the recording. So less work for the GPU also leaves more for the CPU, and a frame rate limit you can hold is better than a high one: at 60% scale, 60 FPS took 13.8 W and 80 FPS took 17.3 W.

The hotter it gets, the lower the scale has to be. After several hours of testing without a break, the CPU and GPU together had only 7 to 8 W left:

| Settings | Average FPS in Nuketown |
| --- | --- |
| `render_scale=60`, `balanced` | 46 |
| `render_scale=60`, `native60` | 49 |
| `render_scale=45`, `balanced` | 56 |
| `render_scale=45`, `native60` | 55 |
| `render_scale=40`, `native60` | 58 |

Without anti-aliasing, edges look jagged at 45%, but the HUD stays sharp. SGSR 2 fixes most of that, see [Upscalers](#upscalers). After 25 minutes of rest, 60% held 59.4 FPS again.

To see the thermal pressure, run `notifyutil -g com.apple.system.thermalpressurelevel`. 0 is normal.

## Upscalers

Nuketown, `fps_limit=60`, one run each, started from a cool computer:

| Render scale | Anti-aliasing | Median FPS | Average |
| --- | --- | --- | --- |
| 45% | Off | 59.9 | 55.8 |
| 60% | SGSR 2 | 57.0 | 53.7 |
| 50% | SGSR 2 | 53.6 | 51.4 |

The 50% run began at about 58 FPS and dropped as the computer got hot, so the lower result is probably heat, not scale. SGSR 2 looks clearly better than 45% without anti-aliasing: thin lines and foliage no longer break up into dots.

## Translated SIMD instructions

On Apple Silicon the translated code runs the game's SIMD and floating-point instructions as they are, instead of C code that models them. Other systems use the C code. Both runs: Nuketown, `fps_limit=60`, 60% render scale, 75 seconds.

| Build | Median FPS | Average | CPU power | Power per frame | Program size |
| --- | --- | --- | --- | --- | --- |
| C code | 59.1 | 53.7 | 7.8 W | 280 mJ | 555 MB |
| Original instructions | 59.9 | 57.0 | 6.4 W | 242 mJ | 401 MB |

The second build also compiles the largest translated files with `-O1` instead of `-O0`.

## Registers at a call

The translator writes a register back to memory at a call only when some code can still read it. This makes the program smaller and needs a little less work per frame. The computer was busy with other programs, so the table counts work per frame instead of frames per second. The old and new builds ran in turns, three times in the lobby and twice in Nuketown. The new build also contains the runtime fixes of the same release:

| Build | Lobby, instructions / cycles per frame | Nuketown, instructions / cycles per frame | Program size |
| --- | --- | --- | --- |
| Every register | 101 M / 81 M | 364 M / 226 M | 387 MB |
| Only registers that are read | 97 M / 76 M | 316 M / 209 M | 255 MB |

The lobby difference is smaller than the difference between two runs of the same build. In Nuketown both new runs needed fewer instructions than both old runs. Frames per second did not change measurably.

## Compiler optimization

On Apple Silicon most translated code is compiled with `-O2`, frequently used files with `-O3` and the largest with `-O1`. On the same hot computer, `-O2` for the first group gave 44 FPS instead of the 41 to 42 FPS of `-O1`, with 10% less energy per frame. A profile-guided build on top of it was not faster.

## Earlier results

These builds are older than the sections above, and the temperature of the computer was not controlled. Compare the rows with each other only.

Settings: `vsync=0`, `fps_limit=120`, `render_scale=100`, `humanlike=1`, with a warm shader cache. macOS 27.2, MoltenVK 1.4.2. FPS values are median / average / maximum, or a range where only that was recorded.

| Build | Preset | Lobby FPS | Nuketown FPS | Nuketown frame time, average / worst (ms) | CPU | Shader pipeline build time |
| --- | --- | --- | --- | --- | --- | --- |
| Baseline (`679e3cd`) | `ultra` | 30.3–39.6 | 25.9–27.3 | 36.4–39.5 / 13062 | 299–316% | 243.6 s |
| Step 1 | `ultra` | 105.9–118.6 | 27.0–30.6 | 32.7–37.2 / 2329 | 314% | 51.4 s |
| Step 2 | `balanced` | about 105 | 41.5 / 41.4 / 50.0 | 24.6 / 366 | 350% | 62.7 s |
| Step 3 | `ultra` | 109.5 / 107.5 / 112.1 | 48.6 / 46.2 / 52.1 | 22.2 / 1458 | 245% | 87.0 s |
| Step 3 | `balanced` | 102.3 / 102.1 / 104.3 | 46.7 / 47.4 / 56.7 | 21.7 / 1525 | 229% | 48.5 s |
| Step 3 | `native60` | 113.5 / 112.8 / 115.2 | 50.8 / 49.5 / 57.8 | 20.8 / 1867 | 261% | 85.4 s |
| Step 3, profile-guided | `native60` | 101.8 / 101.0 / 103.0 | 51.4 / 52.0 / 57.6 | 19.4 / 195 | 284% | 61.1 s |
| Step 3, profile-guided | `ultra` | 101.7 / 101.6 / 103.9 | 46.9 / 45.4 / 50.6 | 22.6 / 1595 | 231% | 87.0 s |

Verdansk, measured after step 3 with `balanced`: 32.4 / 30.2 / 38.0 FPS, frame time 38.1 / 2784 ms, CPU 218%, pipeline build time 83.4 s.

What changed in each step:

1. **MoltenVK settings.** MoltenVK reads its environment variables only once at launch, so setting them from inside the game had no effect. They are now passed through `VK_EXT_layer_settings`, which turns off synchronous queue submission and allows parallel shader compilation. Samples of the render thread blocked in `vkQueueSubmit` fell from 544 to 2. FSR 1 is also skipped near native resolution (`fsr_upscale=auto`).
2. **Presets.** `native60`, `balanced` and `ultra` were added.
3. **Generated code.** Indirect jumps use computed goto, unused CPU flags are no longer calculated, register scratch space moved to the stack, and frequently used files are compiled with `-O3 -mcpu=native`. Profile-guided builds were added.

## Compiling shaders on macOS

The first 60 seconds after entering Nuketown (5 enemies, 2 allies) on the same M3, one run per row. The computer was swapping and other programs were open, so compare the rows with each other and not with the tables above.

| Shader cache | Build | Median FPS | Longest frame | Longest frame per 5 seconds, median |
| --- | --- | --- | --- | --- |
| Empty | Before `pso_async.c` | 1.2 | 23.6 s | 1636 ms |
| Empty | With `pso_async.c` | 15.4 | 1.8 s | 575 ms |
| Second start | With `pso_async.c` | 14.4 | 3.5 s | 733 ms |
| Filled by many starts | Before `pso_async.c` | 22.1 | 1.9 s | 298 ms |
| Filled by many starts | With `pso_async.c` | 22.0 | 1.6 s | 191 ms |

With an empty cache, the frame waited for the compiler for 5.1 seconds in total and 0.7 seconds at most. On the second start it was 0.6 seconds in total and 0.06 seconds at most. The other long frames are not shader waits. In the ones we sampled, the main thread was running the game's Lua interpreter.

## How to measure

Use a normal build, not `--dev`, and the same `wzm_settings.ini` for every run: `vsync=0`, `fps_limit=120`, `render_scale=100`, `fov=90`, a fixed `preset` and `anisotropy`, `hud_style=console`, `humanlike=1`. Close other heavy programs and keep the game window in front.

On a computer without a fan, let it cool down before each run: wait until the thermal pressure has been 0 for 3 minutes. Do not start the game from a shell job with lowered priority. zsh lowers it for commands that end in `&`, unless you run `setopt no_bg_nice` first.

**Lobby**

1. Run `./launch.sh > /tmp/wzm_bench.log 2>&1`.
2. Wait for `state=24(Idle)` in the log, then 10 more seconds.
3. Record for at least 45 seconds. That is nine or more `[perf]` lines.

**Nuketown**

1. Run `WZM_AUTO_PLAY=nuketown:tdm:5:2:2 ./launch.sh > /tmp/wzm_bench.log 2>&1`.
2. Wait for `clientEnterWorld!` in the log, then 20 more seconds.
3. Record for at least 45 seconds of play.

Stop the game with `kill -TERM <pid>`. Remove the `[perf]` lines from before the recording started, then summarize the rest:

```sh
python3 -c '
import re, statistics, sys
v = [float(x) for x in re.findall(r"\[perf\]\s+([0-9.]+)\s+fps", open(sys.argv[1]).read())]
print(f"n={len(v)} median={statistics.median(v):.1f} avg={statistics.mean(v):.1f} min={min(v):.1f} max={max(v):.1f}")
' /tmp/wzm_bench.log
```

## Older comparison

This test came before the steps above, so its frame rates are much lower than today's. It compares commit `81165b9` with a build that added four engine worker threads, faster thread-local storage, a compact string pool, per-file optimization levels and human-like bots. Both ran with `anisotropy=16` on the same M3.

| Measurement | Before | After | Change |
| --- | --- | --- | --- |
| Time to `state=24(Idle)` | 48.3 s | 36.1 s | -25.3% |
| Time to a live 3D lobby | 73.4 s | 50.2 s | -31.6% |
| Lobby FPS, median / average | 18.25 / 18.72 | 20.60 / 22.37 | +12.9% / +19.5% |
| Lobby frame time, average / worst | 53.87 / 300 ms | 47.13 / 440 ms | -12.5% average |
| Nuketown FPS, median / average | 6.40 / 5.82 | 6.80 / 6.53 | +6.3% / +12.2% |
| Nuketown frame time, average / worst | 198.09 / 5121 ms | 155.42 / 3059 ms | -21.5% / -40.3% |
| Process threads in Nuketown | 54–55 | 59–61 | +5–6 |

There were 10 and 11 samples in the lobby, and 11 for each build in Nuketown.
