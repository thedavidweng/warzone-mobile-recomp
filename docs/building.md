# Building

One script, `tools/build_wzm.py`, does the whole job: it reads your APK, translates the game's libraries to C, compiles them together with the runtime, and prepares a folder you can run.

Only the macOS build on Apple Silicon has been run end to end with 4.5.2. The Windows and Linux steps below are what the script expects, not tested recipes.

## Requirements

You need Python 3.10 or later, about 10 GB for the build output, and the tools for your system.

**macOS 14.4 or later**

```sh
brew install llvm sdl2 molten-vk vulkan-loader pkg-config python
```

macOS 14.4 is the minimum because the runtime uses `os_sync_wait_on_address`. On Intel Macs, Homebrew lives in `/usr/local`, but the generated `launch.sh` looks in `/opt/homebrew`. Set `VK_ICD_FILENAMES` and `DYLD_FALLBACK_LIBRARY_PATH` yourself there.

**Linux (Debian, Ubuntu)**

```sh
sudo apt install clang lld llvm libsdl2-dev pkg-config python3 libvulkan-dev
```

x86-64 only for now. On arm64 the runtime does not compile ([#16](https://github.com/thedavidweng/warzone-mobile-recomp/issues/16)).

**Windows, x86-64**

Install Python and [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (the `ucrt-x86_64` package), then add `--toolchain C:\llvm-mingw` to the build command. Run the commands in this guide in Git Bash, which has `unzip` and `cp`.

Turn on Developer Mode in the Windows settings. The build links to your content folder, and Windows blocks links otherwise ([#19](https://github.com/thedavidweng/warzone-mobile-recomp/issues/19)).

## Check your APK

```sh
python3 tools/target_detect.py /path/to/warzone_mobile.apkm
```

The script compares the game library with the [supported builds](targets.md). `matched_target` must be `4.5.2`. If nothing matches, see [Troubleshooting](troubleshooting.md#the-apk-is-not-recognized).

## Game content

The APK holds only part of the game. Maps, textures and models come from Activision's content servers. They were still answering on 27 December 2026, but they can go away at any time, so make a local copy. For 4.5.2 it takes about 27 GB.

1. Extract `assets/shard/meta_archive` from the APK. In a split bundle it is inside `split_asset_pack.apk`. APK bundles are ZIP files, so `unzip` can open them:

   ```sh
   unzip /path/to/warzone_mobile.apkm split_asset_pack.apk -d /path/to/work
   unzip -j /path/to/work/split_asset_pack.apk assets/shard/meta_archive -d /path/to/work
   ```

2. Decode it. This writes `manifest.json`, the list of everything to download.

   ```sh
   python3 tools/decode_cdn.py /path/to/work/meta_archive \
     --out /path/to/work/meta.decoded --extract-dir /path/to/work/meta_out
   ```

3. Download the files. You can stop and run the command again; it skips files that are already complete.

   ```sh
   python3 tools/cdn_backup.py --manifest /path/to/work/meta_out/manifest.json \
     --out /path/to/cdn_backup --jobs 32 --langs all
   ```

4. Put the manifest next to them under the name the build looks for:

   ```sh
   cp /path/to/work/meta_out/manifest.json /path/to/cdn_backup/manifest_decoded.json
   ```

`/path/to/cdn_backup` now contains `shard_cache/`, `cdn_cache/` and `manifest_decoded.json`. Pass it to the build with `--cdn-dir`. The build links to this folder instead of copying it, so keep it where it is.

`--cdn-dir` is optional. Without it the game has to download what it needs while you play. A first start with no local copy has not been tested recently.

## Build

```sh
python3 tools/build_wzm.py \
  --apk /path/to/warzone_mobile.apkm \
  --out /path/to/wzm-build \
  --cdn-dir /path/to/cdn_backup \
  --jobs 6
```

Keep `--out` outside this repository: it will contain game files. Start the game with `run/launch.sh`. On Windows, open the `run` folder and start `launch.bat` from there.

| Option | Use |
| --- | --- |
| `--apk` | An `.apk`, `.apks`, `.apkm` or `.xapk`, a folder of split APKs, or `libgame.so` |
| `--out` | Output folder |
| `--cdn-dir` | Local copy of the game content |
| `--toolchain` | LLVM or llvm-mingw folder, if it is not found automatically |
| `--jobs` | Number of parallel compile jobs. Use fewer if you run out of memory |
| `--skip-translate` | Reuse the C code from an earlier run. Saves time when you change only the runtime |
| `--opt` | Optimization for ordinary translated code. The default is `O1` |
| `--dev` | Include developer tools such as [diagnostic screenshots](troubleshooting.md#diagnostic-screenshots) |
| `--pgo-gen`, `--pgo-use` | [Profile-guided build](#profile-guided-build) |

On Apple Silicon, `tools/build_452_macos.py` recompiles an already translated 4.5.2 tree and is handy while working on hooks. Run it with `--help` for its options.

## Optimization levels

Compiling all of the generated C at full optimization takes too long, and some files are too large for it. The build picks a level for each file:

| Files | Level |
| --- | --- |
| Copy-protection virtual machine (`m1_rec_*.c`) | `-O2`, needed for its tail calls |
| Files with a function listed in `slow_files.txt`, or of 3.5 MB and more | `-O0` |
| Files that define a function listed in `hot_functions.txt` | `-O3`, plus `-mcpu=native` on Apple Silicon |
| Everything else | `-O1`, or the value of `--opt` |

Both lists live in `targets/<version>/`. If a function is in both, `slow_files.txt` wins. Each object file remembers its flags, so changing a list recompiles only the affected files.

Because of `-mcpu=native`, a binary built on a newer Apple chip may not run on an older one.

## Profile-guided build

A profile-guided build makes frame times in matches steadier. [Performance](performance.md) has the measurements.

1. Build with `--pgo-gen`.
2. Play for two to three minutes, with some time in the lobby and some in a Nuketown match:

   ```sh
   LLVM_PROFILE_FILE=/path/to/wzm_%p.profraw /path/to/wzm-build/run/launch.sh
   ```

3. Merge the profile and build again:

   ```sh
   "$(brew --prefix llvm)/bin/llvm-profdata" merge -o /path/to/wzm.profdata /path/to/wzm_*.profraw
   python3 tools/build_wzm.py --apk /path/to/warzone_mobile.apkm \
     --out /path/to/wzm-build --skip-translate --pgo-use /path/to/wzm.profdata
   ```

The path to `llvm-profdata` is for Homebrew. On other systems, use the one that belongs to your compiler.
