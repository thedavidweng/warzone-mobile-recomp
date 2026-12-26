# Changelog

## [0.1.1](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.0...v0.1.1) (2026-12-25)


### Features

* **4.5.2:** add 1:1 mouse aim, FPS unlock and room-to-match teardown guards ([0fd18bd](https://github.com/thedavidweng/warzone-mobile-recomp/commit/0fd18bd3469c317b16a0a7034963b2814a6205c2))
* **4.5.2:** render live 3D frontend room behind UI and launch matches via PLAY click ([9c9ce49](https://github.com/thedavidweng/warzone-mobile-recomp/commit/9c9ce4902a6ab2c694018988cea6cc6ae8d17c81))
* **build:** add --dev to compile in development tools and screenshot capture ([e1cb285](https://github.com/thedavidweng/warzone-mobile-recomp/commit/e1cb285c488f7c36cd99ff3f56f210ca88f174fb))
* **recompiler:** add multi-module and instruction-hook AArch64 translator ([02f8c7f](https://github.com/thedavidweng/warzone-mobile-recomp/commit/02f8c7fa213ea240fab66b6d2b3e63f48e36ff9b))
* **runtime:** add cross-platform macOS/Linux/Windows runtime with MoltenVK bindless support ([fe662d3](https://github.com/thedavidweng/warzone-mobile-recomp/commit/fe662d3ff0f36c10cbb1b38f8a35797931bb6bce))
* **runtime:** log [perf] FPS every 5 seconds outside Windows ([010daa4](https://github.com/thedavidweng/warzone-mobile-recomp/commit/010daa4393b1720fb6b524c77f82b92a9490213f))
* **runtime:** support auto-fit resizable SDL window, live swapchain scaling, and target touch hook ([22a1c6b](https://github.com/thedavidweng/warzone-mobile-recomp/commit/22a1c6b56dfd83e64dd9cfaa1de315174877aa19))
* **targets:** add Warzone Mobile 4.5.2 offline target and 3.10 reference target ([608235c](https://github.com/thedavidweng/warzone-mobile-recomp/commit/608235cd3f6a91d9ea9325a34e92bbab57a842c6))
* **tools:** add unified cross-platform builder, target detector, and CDN archival tools ([d22f434](https://github.com/thedavidweng/warzone-mobile-recomp/commit/d22f434c0d51a3d442ffaf20f93b6828937ebc48))


### Bug Fixes

* **4.5.2:** cleanly shut down FrontEnd server and fix native AI bot spawning ([86c6a9e](https://github.com/thedavidweng/warzone-mobile-recomp/commit/86c6a9e23aa039294f0d47de94c75f2d4ddfd182))
* **docs:** derive docs/targets.md strictly from target.json manifests ([937952a](https://github.com/thedavidweng/warzone-mobile-recomp/commit/937952ae66502d3c9df2e19a306b07c8dbaccaf2))
* **recompiler,runtime:** make guest scalar memory ops volatile and emit yield barriers ([c95fb9b](https://github.com/thedavidweng/warzone-mobile-recomp/commit/c95fb9b5c6502dc81fe19b25006aa0c6fda695f3))
* **vulkan,macos:** enable Apple Silicon bindless limits, RGBA8-to-BGRA8 blit, and main-thread Metal surface ([0e7d093](https://github.com/thedavidweng/warzone-mobile-recomp/commit/0e7d0937058e4b7c81f084c764d6d2cec351c676))
