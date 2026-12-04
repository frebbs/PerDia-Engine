# Building on macOS

PerDia Engine builds and runs on macOS (Intel and Apple silicon), drawing through **Metal**. Linux with Vulkan is the main
platform (docs/HARDWARE.md); macOS is a second one.

## Why macOS needs one more tool

macOS has no Vulkan, so SDL_GPU uses its Metal backend there, and Metal does not read SPIR-V. The build compiles each GLSL
shader to SPIR-V as on Linux, and on macOS also translates it to Metal Shading Language: `<name>.msl` beside
`<name>.spv` in each game's `shaders/` folder. The translator is `shadercross`, the command-line tool of
[SDL_shadercross](https://github.com/libsdl-org/SDL_shadercross). It numbers buffers, textures and samplers in the order
SDL_GPU's Metal backend expects. When the GPU device takes MSL and not SPIR-V, `render/shader.c` loads the `.msl` file
with its entry point `main0`; the games' code is unchanged.

## Setting up, once

```sh
xcode-select --install        # the Command Line Tools: clang, git, the macOS SDK (skip if already installed)
tools/setup_macos.sh          # CMake, SDL3, glslang and shadercross into ~/.local/perdia-deps; no sudo
```

The script builds everything into one folder (a different one can be given as its argument) and changes nothing else on
the machine. Deleting the folder removes it all. Versions are pinned at the top of the script. It takes about ten
minutes, almost all of it building SDL3 and SPIRV-Tools; a second run skips what is already there. Homebrew is not used:
it no longer ships prebuilt packages for older macOS releases.

## Building

```sh
export PATH="$HOME/.local/perdia-deps/bin:$PATH"   # this setup's cmake and ninja; not needed when the machine has its own
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build -j "$(sysctl -n hw.ncpu)"
./build/halls/perdia_halls       # or labs; the hosts: ./build/view/perdia_view, ./build/gen/perdia_gen
```

The machine this is done on throttles under long builds: build only what a change needs. The default build is two
folders (`halls` and `labs`), and `-DPERDIA_GAMES=labs` the labs alone.

**The real font needs nothing installed.** The build compiles a small tool of its own, `perdia_bake_font`
(`tools/bake_font.c`, with the `stb_truetype.h` in `src/third_party/`), with the same compiler, and runs it on the two
Inter files in `assets/fonts/` to write the font's atlases as C data into `<build>/sdffont/` (DEVELOPERS.md, "What
the build makes before the engine"). No FreeType, no font tool, and no font installed on the Mac is used. The first
build runs it once (a fraction of a second a face); the test `engine.bake_font` runs it again and compares the bytes.

On macOS, CMakeLists.txt searches `~/.local/perdia-deps` for SDL3, glslangValidator and shadercross by itself, so no
`CMAKE_PREFIX_PATH` is needed. Deps put somewhere else: `-DPERDIA_DEPS_DIR=<folder>`.

A game logs `GPU driver: metal` at start. Debug builds turn on Metal API validation.

**ASan and UBSan are off by default on macOS** (on Linux they are on). With them, a 3D game's Debug build is too slow
to play: on the MacBook below, a lit-pass 3D game ran its demo at 2 fps in a sanitized Debug build,
131 fps in a Debug build without them and 126 fps in Release (`PERDIA_BENCH=1`, core/bench.h). The time goes to
the checks around every memory access: a game tick costs more than its own length, so each frame runs several ticks to
catch up. `-DPERDIA_SANITIZE=ON` turns them on, for the tests and short runs that look for memory errors:

```sh
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPERDIA_SANITIZE=ON
```

A build folder configured before this default keeps the value it cached: reconfigure it with `-DPERDIA_SANITIZE=OFF`,
or, in CLion, Tools > CMake > Reset Cache and Reload Project.
Snapshot runs (`PERDIA_SCENE=bot PERDIA_SNAP=... PERDIA_SNAP_AT=...`, DEVELOPERS.md) work as on Linux.

In CLion: open the folder and build; its bundled CMake and Ninja are used, and nothing needs setting. A CMake profile
made before the dependencies were installed remembers that SDL3 was missing: Tools > CMake > Reset Cache and Reload
Project.

## clang-tidy

Apple's Command Line Tools have no `clang-tidy`. On Apple, CMakeLists.txt also searches where one usually is: the copy
bundled with JetBrains CLion (`~/Applications/CLion*.app` or `/Applications/CLion*.app`, under
`Contents/bin/clang/mac/<x64 or aarch64>/bin`) and Homebrew's llvm (`/opt/homebrew/opt/llvm/bin`,
`/usr/local/opt/llvm/bin`); `-DCLANG_TIDY=<path>` names another. When one is found, the `tidy` target exists and CMake
prints the one it uses:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPERDIA_TIDY_JOBS=4
# -- clang-tidy: .../CLion.app/Contents/bin/clang/mac/x64/bin/clang-tidy --extra-arg=--target=x86_64-apple-macosx13.3 --extra-arg=-resource-dir=/Library/Developer/CommandLineTools/usr/lib/clang/14.0.3
cmake --build build --target tidy      # must print no warnings
```

A clang-tidy not built by Apple does not know the Mac it runs on, so the target passes it, worked out at configure
time:
- `--target=<arch>-apple-macosx<version>`: the CPU (`CMAKE_OSX_ARCHITECTURES`' first, else `CMAKE_SYSTEM_PROCESSOR`)
  and the macOS version (`CMAKE_OSX_DEPLOYMENT_TARGET`, else the SDK's, `xcrun --show-sdk-version`). Without it,
  CLion's copy stops at once with "unknown target triple 'unknown'".
- `-isysroot <SDK>` (`xcrun --show-sdk-path`): only when `CMAKE_OSX_SYSROOT` is empty; otherwise CMake already puts it
  in every compile command.
- `-resource-dir=<dir>` (`xcrun clang -print-resource-dir`): the compiler's own headers (`<stdarg.h>`, `<stddef.h>`).
  Only when the clang-tidy has none beside it (`<its folder>/../lib/clang/*/include`): CLion's copy ships without
  them and stops at "'stdarg.h' file not found"; Homebrew's has its own. Apple clang's headers are older than
  CLion's clang-tidy, and their SIMD intrinsics (`mmintrin.h`) use builtins the newer one no longer has, so with them
  the target also passes `-DSTBI_NO_SIMD`: stb_image, in `render/texture.c`, is analysed without its SIMD paths.

The whole run is slow on a laptop (the engine, the game folders and the tests, each test file once for every game
that builds it): configure with one game, `-DPERDIA_GAMES=labs`, and `-DPERDIA_TIDY_JOBS=4` while the machine is in use.
One file at a time, as the target runs it (from the engine's folder; `build/compile_commands.json` gives the flags):

```sh
"$HOME/Applications/CLion.app/Contents/bin/clang/mac/x64/bin/clang-tidy" -p build --quiet --extra-arg=-includestrings.h \
    --extra-arg=--target=x86_64-apple-macosx13.3 \
    --extra-arg=-resource-dir="$(xcrun clang -print-resource-dir)" src/core/rng.c
```

A clang-tidy newer than the Linux workstation's can find more. CLion's (LLVM 24) found byte comparisons of values
holding floats in the tests (now `same_bytes` in `tests/test_common.h`, which says why they compare bytes), a
`realloc` that could lose its block, and casts to an enum in the labs and `tests/test_defaults.c` (the test's on
purpose: a `NOLINTNEXTLINE` with the reason); all are fixed for every platform.

## Checked

On a 2019 MacBook Pro (Intel i7, Radeon Pro 5300M and Intel UHD 630, macOS 13.7, Apple clang 14): the Debug build with no
warnings, all 213 tests passing, and snapshot runs of halls drawing as on Linux, each ending with
a clean GPU ledger. Not tried yet: Apple silicon, a Release package for macOS (`tools/release/` makes Linux tarballs
only).
clang-tidy (CLion's bundled LLVM 24) runs clean over a labs-only build.
