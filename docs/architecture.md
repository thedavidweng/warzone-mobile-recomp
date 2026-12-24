# Architecture

`warzone-mobile-recomp` separates version-agnostic static translation and native runtime execution from game-version-specific addresses and offline hooks.

## Pipeline Overview

```mermaid
flowchart LR
    APK[Official APK / APKM] --> TD[tools/target_detect.py]
    TD --> TJ[targets/<ver>/target.json]
    APK --> BW[tools/build_wzm.py]
    TJ --> BW
    BW --> REC[recompiler/arm64rec.py]
    REC --> GENC[Generated C Modules]
    GENC --> BR[tools/gen_mod_bridge.py]
    RT[runtime/ Native Shims] --> CC[clang / lld]
    BR --> CC
    TG[targets/<ver>/*.c] --> CC
    CC --> BIN[Native Executable]
    CDN[Offline CDNi Cache] --> BIN
```

## Module Boundaries

- **`recompiler/`**: Version-agnostic AArch64 ELF loader (`elfmodel.py`) and static AArch64-to-C translator (`arm64rec.py`, `build.py`). Must not hardcode game-version offsets.
- **`runtime/`**: Cross-platform Android/Bionic/POSIX/JNI/Vulkan/SDL2/Audio/ASTC/FSR shims (`rt.c`, `shims_*.c`, `jni.c`, `main.c`).
- **`targets/<version>/`**: Version-pinned manifests (`target.json`), hook tables (`hooks.txt`, `insn_hooks.txt`), code patches, and offline match/bot logic (`hooks_452.c`, `match_452.c`).
- **`tools/`**: User-facing CLI utilities for bundle inspection (`target_detect.py`), unified builds (`build_wzm.py`), CDN manifest decoding (`decode_cdn.py`), asset mirroring (`cdn_backup.py`), and cross-module PLT forwarding (`gen_mod_bridge.py`).
