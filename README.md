# Shards of Scintillation

A real-time walk through late-80s raytracing candy: a gingham floor, chrome and glass spheres, and a Christmas
forest of mirrored evergreens with ornaments, presents, snowmen and the Amiga Juggler. Reflections and refractions
are traced live, on hardware with no ray tracing support. A CPU renderer draws the same scene, and a smaller
version runs on a 680x0 Amiga.

![Mirrored cone trees with chrome ornaments, presents and the Amiga Juggler on a gingham floor](docs/forest.png)

- [Download](#download)
- [Build](#build)
- [Run](#run)
- [How it works](#how-it-works)
- [Speed](#speed)
- [Amiga](#amiga)
- [Known limits](#known-limits)
- [Credits](#credits) and [licence](#licence)

## Download

The [latest release](https://github.com/AlphaPixel/ShardsOfScintillation/releases/latest) has ready-to-run programs for
64-bit Windows and the Amiga. On Linux, build it from source.

## Build

You need CMake 3.25 or later, Ninja, a C++20 compiler, Git, a recent [vcpkg](https://vcpkg.io) with `VCPKG_ROOT` set
to its folder, and a GPU driver with Vulkan 1.3. vcpkg downloads and builds the libraries the first time. On Windows,
use a Visual Studio x64 developer prompt.

    cmake --preset default
    cmake --build --preset default
    ctest --preset default

On Linux, SDL needs some system packages first (the `cpu` preset does not). On Ubuntu:

    sudo apt install autoconf autoconf-archive automake libtool \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev \
        libxkbcommon-dev libwayland-dev wayland-protocols libegl1-mesa-dev

| Preset | Builds |
|---|---|
| `default` | everything, in `build` |
| `cpu` | the CPU renderer alone, in `build-cpu`: no window, SDL or Vulkan |
| `validation` | `default` plus the Vulkan validation layer, for `--validate` (slow to build) |

Before using `--validate`, set `VK_ADD_LAYER_PATH` to the full path of `build/vcpkg_installed/x64-windows/bin`.

Everything is tested on Windows. On Linux the build, the tests and rendering to files are tested, but the window is
not. The code is meant to be portable to macOS, but has not been tried there.

## Run

    build/shards                                           walk through the forest
    build/shards --gpu RTX                                 use the GPU with RTX in its name
    build/shards --shot out.png --size 1920x1080 --aa 2    render a still, as PNG or WebP
    build/shards --cpu --shot out.webp                     the same on the CPU
    build/shards --video out.webp --seconds 10 --fps 30    animated WebP; add --cpu for the CPU renderer
    build/shards --bench --size 1920x1080                  compare speed and quality settings
    build/shards --help                                    list every option

| Control | Does |
|---|---|
| Drag | look around |
| Space | leave the path, or go back to it |
| W A S D, Q E | off the path: move, and go down or up. Left Shift is faster |
| P | save the picture, without the panel, as a PNG in your Pictures folder |
| Shift+P | draw that view again in full quality, then save it |
| Tab | hide or show the panel |
| F11 | full screen |
| Esc | quit |

Full quality is 16 samples per pixel (9 or fewer above about 4.7 megapixels), at least 4 edge rays and at least
depth 8.

| Setting | Option | Meaning |
|---|---|---|
| Ray depth | `--depth` | reflections and refractions followed per ray |
| Antialiasing | `--aa` | samples per pixel side; 2 means 4 samples |
| Drawn size | `--scale` | 0.5 to 1: draws a smaller picture and enlarges it. Ignored with antialiasing |
| Ray density | `--density` | secondary rays per sample, along each side |
| Sharpness | `--sharpness` | 0 always blends, 1 retraces wherever neighbours differ at all |
| Edge rays | `--edge-rays` | rays averaged in each retraced pixel |

In the window, "Hold frame rate" lowers these as needed; untick it to use exactly what you set. "Show traced pixels"
paints blended pixels blue and exactly traced ones red.

## How it works

This is the short version. [The full guide](docs/how-it-works.md) explains every optimization, on the PC and the Amiga.

1. **First hit: polygons.** Each object is drawn as a coarse hull. The pixel shader intersects the exact sphere,
   cone, cylinder, box or octahedron inside it, so outlines are never faceted.
2. **Secondary rays: exact, through a floor grid.** Reflection, refraction and shadow rays step through a 40x40 grid
   of 2 m cells and test only the objects standing in each one. Ornaments, snowmen and the Juggler are groups: one
   grid entry, whose parts are tested only when a ray enters the cylinder around them.
3. **Fewer rays, blended.** Below full ray density, rays are traced from a sparse set of pixels, and the rest blend
   the nearest rays that started on the same surface. Where those disagree, the pixel is retraced with several rays
   spread over it, which keeps edges crisp and stops thin reflections sparkling. The floor pattern and outlines are
   always full resolution.
4. **Holding the frame rate.** The app watches GPU time and lowers edge rays, ray depth, drawn size, ray density,
   sharpness and antialiasing to stay on target, then raises them again when there is room. A smaller picture is
   enlarged with a sharpening filter.
5. **Rays end in an average.** Where a path stops, it takes the forest's average colour in that direction, measured
   at startup, instead of plain sky. Depth 2 then looks almost like depth 5.

`src/shaders/scene.glsl` holds all geometry and shading. It is compiled as GLSL for the GPU and as C++ for the CPU
renderer (`src/cpu.cpp`) and the self-test, so both renderers draw the same picture. `src/gpu.h` is API-neutral;
`src/gpu_vulkan.cpp` is the only backend so far.

## Speed

Intel Iris Plus (i7-1065G7), 1280x720, 1429 objects, one ray per retraced pixel, from `--bench --time 6`:

| Setting | GPU time | Pixels visibly off |
|---|---|---|
| Every pixel traced | 9.7 ms | reference |
| Density 0.50, sharpness 0.7 | 10.7 ms | 0.5% |
| Density 0.25, sharpness 0.7 | 8.8 ms | 0.8% |
| Density 0.25, sharpness 0.3 | 7.4 ms | 3.1% |
| Density 0.25, sharpness 0.0 | 3.8 ms | 12.0% |

With 2, 4 (default) and 8 edge rays, a frame takes 17.2, 26.9 and 43.2 ms. This laptop chip's clock varies by up to
2x, so compare rows only when the first pass time (ids) matches.

At 1920x1080 on the same chip and at depth 2, compared with a 9-sample antialiased picture (higher dB is closer):

| Drawn size | 4 edge rays | 1 edge ray |
|---|---|---|
| 1 | 54.6 ms, 35.6 dB | 16.8 ms, 31.9 dB |
| 0.83 | 35.6 ms, 34.4 dB | 13.9 ms, 31.9 dB |
| 0.67 | 25.2 ms, 32.9 dB | 11.7 ms, 30.8 dB |

NVIDIA cards, with 4 edge rays and without using their ray tracing hardware:

| GPU | 1920x1080 | 2560x1440 | 3840x2160 |
|---|---|---|---|
| Quadro RTX 3000 Max-Q (laptop) | 7.3 ms | 10.6 ms | |
| GeForce RTX 2070 Super | 6.2 ms | | 17.1 ms |

The CPU renderer takes about 0.4 s for a 1280x720 frame with 4 edge rays, on the i7's 8 threads.

## Amiga

![The 20-tree Amiga forest at 320x200](docs/amiga.png)

`amiga/` holds a 20-tree, integer-only version for the 680x0, with its inner loops in assembly. One program, `forest`,
has two displays:

- **AGA Amigas**, 68020 to 68060 with Kickstart 3.0 or later: full screen, 256 colours, triple buffered.
- **MorphOS, AmigaOS 4 and Amigas with a graphics card:** a 640x400 window on a Workbench with 15-bit colour or better.
  MorphOS and AmigaOS 4 run it through their built-in 68k emulation.

It has run on Kickstart 3.0, 3.1, 3.2 and AROS for 68k in WinUAE, on Picasso96 in WinUAE, and on MorphOS 3.22 in QEMU.
It has not been tried on AmigaOS 4 or on any real machine yet. The guide lists
[which systems work](docs/how-it-works.md#which-amigas-can-run-it).

### Build it

The PC build makes the tables it needs, `build/tables.bin`, when you run `ctest`, and checks the integer maths against
exact maths at the same time. Then, on Linux or WSL with `python3` and `gcc-m68k-linux-gnu`, from the top folder:

    mkdir -p build/amiga
    cd build/amiga
    sh ../../amiga/build.sh ../tables.bin

### Run it

| Command | Does |
|---|---|
| `forest` | times all three sizes, writes `forest.txt`, then walks |
| `forest 1` | walks at 160x100, with each pixel doubled to cover 320x200 |
| `forest 2` | walks at 256x160, not enlarged, so it looks smaller than `forest 1` and has a border |
| `forest 3` | walks at 320x200 |
| `forest 4` | picks the largest size that holds 6 frames a second, so a fast machine ends up at 320x200; `forest 4 9` holds 9, and so on |
| `forest w` | uses the window even on an AGA Amiga, which needs a 15-bit or deeper Workbench; `forest w3` and so on also work |

In the window, sizes 1 to 3 are 160x100, 320x200 and 640x400, all enlarged to fill it. `forest 4` holds 25 frames a
second there, and plain `forest` goes on to do the same after its timings. If MorphOS says the file is not executable,
run `protect forest rwed` first.

The right mouse button changes size. The left one quits; in the window, the close gadget or Esc does. P saves the
picture in the current folder as `forest-001.iff` and so on, a 256-colour IFF ILBM without the frame counter. Shift+P
first draws it again at 640x400 with every tree pixel traced, which takes about 2 seconds on the A4000/68040 and 14 on
the A1200.

On Windows with [Amiga Forever](https://www.amigaforever.com), which supplies WinUAE and the Kickstart ROMs, these
scripts run the program at 320x200 on an emulated machine. Arguments go to `forest`, as in `a4000-040.cmd "4 9"`.

    amiga\winuae\a1200.cmd
    amiga\winuae\a4000-030.cmd
    amiga\winuae\a4000-040.cmd

### Speed in WinUAE

Mean frames per second shown over 8 views:

| Emulated machine | 160x100 | 256x160 | 320x200 |
|---|---|---|---|
| A1200, 68020 14 MHz, fast RAM | 4.1 | 2.2 | 1.6 |
| A4000, 68030 | 7.4 | 4.0 | 2.9 |
| A4000, 68040 | 12.8 | 7.1 | 5.1 |

WinUAE was set to 25 MHz for the 68030 and 68040 but timed instructions as if at about 28 MHz, so expect roughly 12%
less at 25 MHz. Its 68040 timing is approximate.

### How it differs

- Trees are traced on every 8th row and every second pixel first. The pixels between are filled where both sides
  match, and traced where they differ, which takes about a fifth of the rays for nearly the same picture. Along a row,
  most reflected rays are interpolated between exact ones.
- The sky is a single colour, which the Copper changes on every screen line. Saved pictures put those shades into
  palette entries the forest leaves free, within 1/255 of the screen.
- Ornaments reflect sky and floor but no trees, and do not appear in the trees' reflections.

## Known limits

- No constructive solid geometry yet. At most 2040 objects, and 4 per grid cell.
- After the first glass surface on a path, further glass reflects only the average view.
- Shadows are hard. Glass casts a plain grey shadow, with no caustics.
- Gift-wrap patterns are not filtered, so distant presents rely on edge rays and antialiasing.
- Flying the free camera inside an object makes it vanish.

## Credits

- **The Juggler** uses the spheres in `robot.dat` from Eric Graham's 1987 Amiga ray tracer, with his permission:
  "anyone can do what they want with the code, so long as I get a mention!" The original is at
  https://github.com/AlphaPixel/Eric-Graham-1987-Juggler-Raytracer-1.0
- **DBW_Render**, David Wecker's 1980s ray tracer, inspired the scene, and the mirrored forest began as an early
  experiment with it on the Amiga. No code comes from it. David Kinder keeps a Windows version at
  https://github.com/DavidKinder/DBWRender
- **Libraries**, fetched by vcpkg under their own licences: Dear ImGui, GLM, glslang, libwebp, SDL, stb, vk-bootstrap,
  Vulkan Headers and Loader, and Vulkan Memory Allocator.

## Licence

[MIT](LICENSE), copyright (c) 2026 AlphaPixel LLC. If you reuse the Juggler, please mention Eric Graham too.
