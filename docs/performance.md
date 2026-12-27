# Performance

All results are for version 4.5.2.22729281 on one computer: an Apple M3 with 8 CPU cores, 10 GPU cores and 16 GB of memory, without a fan. There are no measurements for other systems yet.

| Scene | Preset | Median FPS |
| --- | --- | --- |
| Lobby | `native60` | 113.5 |
| Nuketown, Team Deathmatch | `native60`, profile-guided build | 51.4 |
| Nuketown, Team Deathmatch | `native60` | 50.8 |
| Nuketown, Team Deathmatch | `ultra` | 48.6 |
| Nuketown, Team Deathmatch | `balanced` | 46.7 |
| Verdansk, battle royale | `balanced` | 32.4 |

Nuketown had 5 enemies and 2 allies, Verdansk 20 enemies. The window was 2876x1616 and the 3D scene 2720x1536.

The presets are close together because the CPU is the limit in Nuketown, mainly the engine's worker tasks and the game's Lua interpreter. Rendering at 75% scale with `ultra` gave a median of 42.8 FPS, which is no better than full resolution. A steady 60 FPS would need about 2 to 3 ms less CPU time per frame.

## Full results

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
