# Changelog

## [0.1.11](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.10...v0.1.11) (2027-01-01)


### Bug Fixes

* **runtime:** drop overlay row accent bars and make whole rows clickable ([#27](https://github.com/thedavidweng/warzone-mobile-recomp/issues/27)) ([a80793b](https://github.com/thedavidweng/warzone-mobile-recomp/commit/a80793b4611fbd07a2c024686ef25b016705ccf0))
* **runtime:** preserve overlay clicks below the footer ([#67](https://github.com/thedavidweng/warzone-mobile-recomp/issues/67)) ([4bc73b5](https://github.com/thedavidweng/warzone-mobile-recomp/commit/4bc73b58007918bbe036ef206014e32402d55536))

## [0.1.10](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.9...v0.1.10) (2026-12-30)


### Features

* **launcher:** new logo ([#59](https://github.com/thedavidweng/warzone-mobile-recomp/issues/59)) ([d7d41de](https://github.com/thedavidweng/warzone-mobile-recomp/commit/d7d41dec386d2eacdb6cc45e57d5fd981045e168))

## [0.1.9](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.8...v0.1.9) (2026-12-29)


### Features

* **4.5.2:** add Plunder and Arms Race, fix the black screen after the gulag ([#58](https://github.com/thedavidweng/warzone-mobile-recomp/issues/58)) ([28bd239](https://github.com/thedavidweng/warzone-mobile-recomp/commit/28bd23903a849353cc4ce31e60580f29026ecceb))
* **launcher:** new interface, controller support and a Linux build ([#56](https://github.com/thedavidweng/warzone-mobile-recomp/issues/56)) ([b14ee33](https://github.com/thedavidweng/warzone-mobile-recomp/commit/b14ee336c45b47653b4e2545cdbfad59e904944a))

## [0.1.8](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.7...v0.1.8) (2026-12-28)


### Features

* **play:** Resurgence, Mini Royale and Buyback in the F10 menu ([#51](https://github.com/thedavidweng/warzone-mobile-recomp/issues/51)) ([4047ebe](https://github.com/thedavidweng/warzone-mobile-recomp/commit/4047ebe6cdaa1e2b94032ee6c64676d85910f574))


### Bug Fixes

* **runtime:** lock-free engine events, safer settings, online and file fixes ([#47](https://github.com/thedavidweng/warzone-mobile-recomp/issues/47)) ([1a84a1d](https://github.com/thedavidweng/warzone-mobile-recomp/commit/1a84a1d529d1bda4f59855a0c8fcd5e3ee581d5c))


### Performance Improvements

* **recompiler:** keep only the registers somebody reads at a call ([#46](https://github.com/thedavidweng/warzone-mobile-recomp/issues/46)) ([8f40982](https://github.com/thedavidweng/warzone-mobile-recomp/commit/8f4098200c667654dd32f28cf36eec3caa9c6cb4))

## [0.1.7](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.6...v0.1.7) (2026-12-28)


### Features

* **launcher:** let the player choose what to download ([#38](https://github.com/thedavidweng/warzone-mobile-recomp/issues/38)) ([6e1b972](https://github.com/thedavidweng/warzone-mobile-recomp/commit/6e1b972dcf2eb1214d55345844456174fa491837))
* **launcher:** show how much space the maps and textures take ([#37](https://github.com/thedavidweng/warzone-mobile-recomp/issues/37)) ([6f65292](https://github.com/thedavidweng/warzone-mobile-recomp/commit/6f65292f9a06055c3f58cce4429a3d05e0139c96))


### Bug Fixes

* **build:** find the game content without links, so exFAT works on Windows ([#36](https://github.com/thedavidweng/warzone-mobile-recomp/issues/36)) ([9a1fc8a](https://github.com/thedavidweng/warzone-mobile-recomp/commit/9a1fc8a888d924a0dec70e9dcfd9a338b43ef173))

## [0.1.6](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.5...v0.1.6) (2026-12-28)


### Bug Fixes

* **launcher:** warn about drive formats and count the space their clusters take ([#34](https://github.com/thedavidweng/warzone-mobile-recomp/issues/34)) ([126f59d](https://github.com/thedavidweng/warzone-mobile-recomp/commit/126f59dc275e0057b91d2d43e6b23e9578c632f0))

## [0.1.5](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.4...v0.1.5) (2026-12-28)


### Features

* **build:** reuse objects by content and build without Homebrew ([9035a8c](https://github.com/thedavidweng/warzone-mobile-recomp/commit/9035a8c47629a0762bfabff62aa311ddb4d89bcc))
* **launcher:** add a desktop launcher that installs, repairs and starts the game ([615c5dd](https://github.com/thedavidweng/warzone-mobile-recomp/commit/615c5dd0f91fe003d1e07d21ff22849d89c45965))
* **launcher:** install, repair and start the game from a desktop app ([5249878](https://github.com/thedavidweng/warzone-mobile-recomp/commit/52498782da6cf2665ed8f6060ee1093e30e01b23))


### Bug Fixes

* **launcher:** keep Python cache files out of the signed app ([1dab4f7](https://github.com/thedavidweng/warzone-mobile-recomp/commit/1dab4f786136908129365935a6ce0ac77a85a2df))
* **launcher:** quit while working and rebuild when settings or shaders change ([0fd6ee2](https://github.com/thedavidweng/warzone-mobile-recomp/commit/0fd6ee22f2327b01eaf0820308ac6f1760e0208b))
* **runtime:** read the GPU memory without the Vulkan loader ([0f4b694](https://github.com/thedavidweng/warzone-mobile-recomp/commit/0f4b69476238bf79d0ac6659128e84a5fa7c224a))

## [0.1.4](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.3...v0.1.4) (2026-12-28)


### Bug Fixes

* **4.5.2:** freeze when a map loads during a streaming update ([6d4c990](https://github.com/thedavidweng/warzone-mobile-recomp/commit/6d4c990b75a9d08e1c542e0768664ef08b0a82eb))
* **4.5.2:** HUD after a UI restart, idle kick, and matches after one ends ([5e64717](https://github.com/thedavidweng/warzone-mobile-recomp/commit/5e6471724efeb28ab663cf5896ad40aa88b00e6c))
* **4.5.2:** keep key presses made while the match UI reloads ([e518446](https://github.com/thedavidweng/warzone-mobile-recomp/commit/e518446214382134480c612c20bd36257a8a6f00))
* **4.5.2:** load the HUD scripts again in every match ([fce8846](https://github.com/thedavidweng/warzone-mobile-recomp/commit/fce8846292b1e167abbbaa1620762492736e6219))
* **macos:** keep the game running while shaders compile ([c5e18bb](https://github.com/thedavidweng/warzone-mobile-recomp/commit/c5e18bb6a8f559f2376be38e16c57f05c2f4280e))
* **recompiler:** acquire a lock in the store-exclusive, not only in the load ([1c266a2](https://github.com/thedavidweng/warzone-mobile-recomp/commit/1c266a22ce66a6db6dfe992826562921be240475))


### Performance Improvements

* hold 60 FPS on fanless Macs ([8cc07ad](https://github.com/thedavidweng/warzone-mobile-recomp/commit/8cc07ad6698f58293af3180ca8fbd02c2e7e5b7a))

## [0.1.3](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.2...v0.1.3) (2026-12-27)


### Bug Fixes

* **build:** clean up after failed junctions and launch.bat ([901beb6](https://github.com/thedavidweng/warzone-mobile-recomp/commit/901beb6c04b5a3177a1cec3bd6d042db0ffa3542))
* **build:** keep the game's exit code in launch.bat ([026e6ab](https://github.com/thedavidweng/warzone-mobile-recomp/commit/026e6abeb96929c2428c5d552afc9271be5f7db8))
* **build:** link run folders as junctions and cd to launch.bat's folder on Windows ([66c9f66](https://github.com/thedavidweng/warzone-mobile-recomp/commit/66c9f66665d9988237da7f8680e5604b1243045e))
* **build:** support network paths in launch.bat ([7169e73](https://github.com/thedavidweng/warzone-mobile-recomp/commit/7169e7319dc752becdc18064b96bbf173f585db3))
* **hud:** hide touch buttons in battle royale with the console HUD ([35102d5](https://github.com/thedavidweng/warzone-mobile-recomp/commit/35102d58c6bc6fc614f16ce7797114996ace3df0))
* **hud:** hide touch buttons in battle royale with the console HUD ([81cb80d](https://github.com/thedavidweng/warzone-mobile-recomp/commit/81cb80db9ca8084d725cb8715076855939059490))
* Linux arm64 setjmp, Windows run folder, and mouse wheel down ([bc17bf2](https://github.com/thedavidweng/warzone-mobile-recomp/commit/bc17bf2639ad91af4d5c15a9e5eafe9f12080371))
* **perf:** address PR [#12](https://github.com/thedavidweng/warzone-mobile-recomp/issues/12) review findings in stack _nv, Vulkan shims, overlay, PGO cache, and docs ([4f52c51](https://github.com/thedavidweng/warzone-mobile-recomp/commit/4f52c5178ad65232558f3e4ada4f276b5fc80581))
* **pgo:** define WZM_PGO_GEN and flush profiles on macOS/Linux ([95ef2f8](https://github.com/thedavidweng/warzone-mobile-recomp/commit/95ef2f83a5e7fa55fcea71a37bfab775af0981f5))
* **runtime:** add setjmp/longjmp for Linux arm64 ([7c4ec8d](https://github.com/thedavidweng/warzone-mobile-recomp/commit/7c4ec8d0fd7aba77647e818661b04d4e2058f9a6))
* **runtime:** keep the fifth switch_weapon key (WheelDown) in keybinds ([1e909ce](https://github.com/thedavidweng/warzone-mobile-recomp/commit/1e909ce42125f156344c563ed25e2dc42f8b4dd4))
* **runtime:** let the 3.10 sources compile on arm64 ([8ce669f](https://github.com/thedavidweng/warzone-mobile-recomp/commit/8ce669f9a0a8530a8989ba9dc20588ed69339eb6))
* **runtime:** restore the 3.10 build of rt.c and lab_offline.c ([c9ddaaf](https://github.com/thedavidweng/warzone-mobile-recomp/commit/c9ddaaf61dc71fdcbcfdf3f531583764eec6523c))


### Performance Improvements

* **4.5.2:** optimize native Retina rendering toward 60 FPS on Apple Silicon ([7ca7529](https://github.com/thedavidweng/warzone-mobile-recomp/commit/7ca75296ae2a86815c2e0222909e1109d5f8fd25))

## [0.1.2](https://github.com/thedavidweng/warzone-mobile-recomp/compare/v0.1.1...v0.1.2) (2026-12-26)


### Features

* **4.5.2,runtime:** port multi-core engine_workers, lock-free rt_emutls, compact sl_pool, and profiled hot_functions ([6140bc7](https://github.com/thedavidweng/warzone-mobile-recomp/commit/6140bc7e7ddc783ed4a84b26fd41870e77172f5d))
* **4.5.2:** add LAN multiplayer hooks, UDP 28960-28999 transport, and dual-instance support ([4fc6410](https://github.com/thedavidweng/warzone-mobile-recomp/commit/4fc641010342e26368041bc0b893b76320325c47))
* **4.5.2:** add Vulkan overlay, visual parity upgrades, Survival wave mode, and BO6 Shop ([7cfd6f4](https://github.com/thedavidweng/warzone-mobile-recomp/commit/7cfd6f4b5d15fa18c6e5ae6131173487d7d19ef2))
* **4.5.2:** all 7 maps, multi-map switching, and full Battle Royale parity ([6f189d1](https://github.com/thedavidweng/warzone-mobile-recomp/commit/6f189d1a884370e8f1783ceb6b3d06a6e7544a25))
* **4.5.2:** complete shared-match LAN multiplayer ([679e3cd](https://github.com/thedavidweng/warzone-mobile-recomp/commit/679e3cd2c924e808eacb7b2c981e6dc0f79a2725))
* **4.5.2:** complete shared-match LAN multiplayer ([f096527](https://github.com/thedavidweng/warzone-mobile-recomp/commit/f0965276f5d9d7c32b51bd20cdc25ec452ab226f))
* **4.5.2:** harden macOS futex boot and complete foreground KBM/gamepad controls ([24a01f5](https://github.com/thedavidweng/warzone-mobile-recomp/commit/24a01f50ac75f598830bb24dd00d0f12e0327af5))
* **4.5.2:** port deep performance optimizations, Human-like Bots, tiered build, and M5 docs ([c938cfc](https://github.com/thedavidweng/warzone-mobile-recomp/commit/c938cfc4c1c2597791462ebc9db95b7ae7202043))


### Bug Fixes

* **4.5.2,recompiler,build:** address PR [#9](https://github.com/thedavidweng/warzone-mobile-recomp/issues/9) review findings in SL sites, cache stamps, bots, and workers ([45bf755](https://github.com/thedavidweng/warzone-mobile-recomp/commit/45bf755e74b0b2fe1798d312728a0ac619174df4))
* **4.5.2,runtime,docs:** clean SL access sites, mirror worker downscale guard, and align M5 benchmark docs ([9844e71](https://github.com/thedavidweng/warzone-mobile-recomp/commit/9844e719f9715e8be809f84fce2e30898a93fba2))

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
