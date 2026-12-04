# Hardware and software

Everything in PerDia Engine is built and tested on one reference machine. Performance numbers, GPU memory figures and the asset
pipeline's times in the games' documents were measured on it.

## The machine
| | |
|---|---|
| CPU | AMD Ryzen 9 9950X, 16 cores / 32 threads |
| Memory | 64 GB |
| GPU | AMD Radeon RX 7900 XT (Navi 31), 20 GB of VRAM, Vulkan 1.4 through the open-source RADV driver (Mesa) |
| Displays | 4K, drawn at 125 % scale (3072 x 1728 logical) |
| OS | Arch Linux, KDE Plasma on **Wayland** |

The games draw a fixed 1920 x 1080 logical scene and render it at 1080p or at the screen's own size (4K), so both are
checked on this machine. The Wayland session has no way to inject keyboard input, so the games have debug-build
environment variables that open a scene, play it with a bot and save frames (`PERDIA_SNAP`, `PERDIA_SCENE`).

## Software
| | |
|---|---|
| Language and build | C17, CMake 4.5, Ninja, GCC 16 and Clang 23 (both must give zero warnings), clang-tidy, AddressSanitizer and UBSan in debug builds |
| Libraries | SDL3 3.4 (windowing, input, audio, GPU), stb_image and stb_vorbis (vendored); `glslc` from shaderc compiles the GLSL shaders to SPIR-V |
| Tools | Python 3.14, ffmpeg and ImageMagick (media and asset processing), CLion (the IDE) |
| AI coding agent | Claude Code, working in this repository |
| Asset generation | a local **ComfyUI** (ROCm build) on the same GPU: Z-Image-Turbo (images), Qwen-Image-Edit (edits), BiRefNet (cut-outs, on the CPU), ACE-Step 1.5 (music), Wan 2.2 TI2V-5B (video). It shares the 20 GB of VRAM with anything else running, so a game and a generation job are not run at the same time. |

## What this means for the engine
- **Linux first.** SDL3 keeps Windows, macOS and the Steam Deck possible, but nothing is tested on them yet.
- **AMD and Vulkan.** The renderer uses SDL_GPU with SPIR-V shaders; it has only been run on RADV.
- **Headless rules.** Game logic must run without a window, so tests and bots run fast and deterministically on any machine.
