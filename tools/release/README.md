# @NAME@ @VERSION@ for Linux

@ABOUT@

## Play it
1. Unpack the download: `tar -xzf @FOLDER@.tar.gz` (or "Extract here" in a file manager).
2. Start it: `./@FOLDER@/@SLUG@` in a terminal, or double-click **@SLUG@** in the folder (choose "Run" or "Execute" if
   the file manager asks).

Nothing is installed: keep the folder together and start it from there. It writes nothing into its folder.
`./@SLUG@ --check` tests this computer without playing (it opens a window for two seconds; exit code 0 means it runs
here), and `./@SLUG@ --version` prints the version.

## What the computer needs
- A 64-bit Intel or AMD PC (x86_64) and a desktop on Wayland or X11, with sound through PipeWire or PulseAudio.
- A graphics card with **Vulkan** and its Vulkan driver. Most desktops have it already; if the game says it finds no
  Vulkan, install the packages below. `vulkaninfo --summary` (package `vulkan-tools`) shows what Vulkan sees.
- A distribution with **glibc @MIN_GLIBC@ or newer**: any from 2022 on.

| Distribution | Versions it runs on | The Vulkan driver, if it is missing |
|---|---|---|
| Ubuntu, Kubuntu, Xubuntu, Pop!_OS | 22.04, 24.04 and newer | `sudo apt install libvulkan1 mesa-vulkan-drivers` |
| Linux Mint | 21, 22 and newer | `sudo apt install libvulkan1 mesa-vulkan-drivers` |
| Debian | 12 (bookworm), 13 (trixie) | `sudo apt install libvulkan1 mesa-vulkan-drivers` |
| Fedora | 35 and newer | `sudo dnf install vulkan-loader mesa-vulkan-drivers` |
| Arch, Manjaro, EndeavourOS | current | `sudo pacman -S vulkan-icd-loader` and `vulkan-radeon` (AMD), `vulkan-intel` (Intel) or `nvidia-utils` (NVIDIA) |
| openSUSE | Tumbleweed, Leap 15.6 | `sudo zypper install libvulkan1` and `libvulkan_radeon` (AMD) or `libvulkan_intel` (Intel) |

**NVIDIA's own driver** brings its Vulkan part with it (Ubuntu: `nvidia-driver-<version>`; Fedora: `akmod-nvidia` from
RPM Fusion; Arch: `nvidia-utils`). **It does not run on** older systems (Ubuntu 20.04, Debian 11 and other systems
with an older glibc), on musl systems such as Alpine, or on ARM computers.

Each release is started on clean Ubuntu 22.04, Ubuntu 24.04, Debian 12, Fedora and Arch Linux before it is published,
with Mesa's software Vulkan; the other distributions in the table have the same libraries.

## If it does not start
It says why and what to try, in the terminal or in a dialog. The last run's log is
`~/.local/state/@SLUG@/last-run.log`: please add it to a report of a problem.

## Where it keeps things
Settings, scores and achievements: `~/.local/share/@SAVE_DIR@/`. To remove the game, delete its folder and that one.

## Inside the folder
| | |
|---|---|
| `@SLUG@` | the launcher (a shell script): checks the computer, starts the game, explains a failure |
| `game/` | the program and its shaders, data and assets |
| `lib/` | SDL @SDL_VERSION@, the library for the window, sound and input (zlib licence) |
| `licenses/` | the licences of the engine and of SDL |
| the rest | the game's own licence and notice files (its art and music may have licences of their own: see them before sharing) |
| `VERSION` | what this build is |

To check the download: `sha256sum -c @FOLDER@.tar.gz.sha256` next to both files.
Made with PerDia Engine @ENGINE_VERSION@ and SDL @SDL_VERSION@.
