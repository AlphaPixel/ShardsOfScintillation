# Shards of Scintillation

A real-time walk through late-80s raytracing candy: a gingham floor, chrome and glass spheres, and a
Christmas forest of mirrored evergreens with ornaments, presents, snowmen and the Amiga Juggler, at eye
height, on hardware with no ray tracing support.

![The forest](docs/forest.png)

## How it works

1. **First hit: polygons.** Each object is drawn as a coarse hull. The pixel shader intersects the exact
   sphere, cone, cylinder, box or octahedron inside it, so outlines are never faceted.
2. **Secondary rays: exact, through a floor grid.** Reflection, refraction and shadow rays step through a
   40x40 grid of 2 m cells and test only the objects standing in each one. Ornaments, snowmen and the Juggler are groups: one grid entry whose parts are
   tested only when a ray enters the cylinder around them.
3. **Fewer rays, blended.** Below full ray density, rays are traced from a sparse set of pixels and the
   rest blend the nearest rays that started on the same surface. Where those disagree, the pixel is
   retraced with several rays spread over it, which keeps
   edges crisp and stops thin reflections sparkling. Floor pattern and outlines are always full resolution.
4. **Holding the frame rate.** The app watches GPU time and lowers edge rays, ray depth, drawn size, ray
   density, sharpness and antialiasing to stay on target, and raises them again when there is room. A smaller picture
   is enlarged with a sharpening filter.
5. **Rays end in an average.** Where a path stops, it takes the forest's average colour in that direction, measured
   at startup, instead of plain sky. Depth 2 then looks almost like depth 5.

`src/shaders/scene.glsl` holds all geometry and shading. It is compiled as GLSL for the GPU and as C++ for the
CPU renderer (`src/cpu.cpp`) and the self-test, so both renderers draw the same picture. `src/gpu.h` is
API-neutral; `src/gpu_vulkan.cpp` is the only backend so far.

## Build

Needs CMake 3.25+, Ninja, a C++20 compiler, vcpkg with `VCPKG_ROOT` set, and a Vulkan 1.3 driver.
Tested on Windows and Linux. Meant to be portable to macOS, but not tried there.
On Windows, use a Visual Studio x64 developer prompt.

    cmake --preset default
    cmake --build --preset default
    ctest --preset default

On Linux, SDL needs some system packages first (the `cpu` preset does not). On Ubuntu:

    sudo apt install autoconf autoconf-archive automake libtool \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev \
        libxkbcommon-dev libwayland-dev wayland-protocols libegl1-mesa-dev

The `cpu` preset builds the CPU renderer alone, in `build-cpu`, with no window, SDL or Vulkan.

Use the `validation` preset to build the Vulkan validation layer as well (slow), then run with `--validate`.
Point the loader at it first: set `VK_ADD_LAYER_PATH` to the full path of `build/vcpkg_installed/x64-windows/bin`.

## Run

    build/shards                                       walk through the forest
    build/shards --shot out.png --size 1920x1080 --aa 2    render a still
    build/shards --cpu --shot out.webp                 the same on the CPU
    build/shards --video out.webp --seconds 10 --fps 30    animated WebP; add --cpu for the CPU renderer
    build/shards --bench --size 1920x1080              compare speed and quality settings
    build/shards --gpu RTX                             use the GPU with RTX in its name

| Setting | Panel and option | Meaning |
|---|---|---|
| Ray depth | `--depth` | reflections and refractions followed per ray |
| Antialiasing | `--aa` | samples per pixel side; 2 means 4 samples |
| Drawn size | `--scale` | 0.5 to 1: draws a smaller picture and enlarges it. Ignored with antialiasing |
| Ray density | `--density` | secondary rays per sample, along each side |
| Sharpness | `--sharpness` | 0 always blends, 1 retraces wherever neighbours differ at all |
| Edge rays | `--edge-rays` | rays averaged in each retraced pixel |

Drag to look, Space to leave the path (then WASD, Q and E), Tab hides the panel, F11 is full screen.
P saves the picture, without the panel, as a PNG in your Pictures folder. Shift+P first draws that view again in full
quality: 16 samples per pixel (9 or fewer above about 4.7 megapixels), 4 or more edge rays and depth 8 or more.
"Show traced pixels" paints blended pixels blue and exactly traced ones red.

## Speed

Intel Iris Plus (i7-1065G7), 1280x720, 1429 objects, idle machine, one ray per retraced pixel, `--bench --time 6`:

| Setting | GPU time | Pixels visibly off |
|---|---|---|
| Every pixel traced | 9.7 ms | reference |
| Density 0.50, sharpness 0.7 | 10.7 ms | 0.5% |
| Density 0.25, sharpness 0.7 | 8.8 ms | 0.8% |
| Density 0.25, sharpness 0.3 | 7.4 ms | 3.1% |
| Density 0.25, sharpness 0.0 | 3.8 ms | 12.0% |

With 2, 4 (default) and 8 edge rays a frame takes 17.2, 26.9 and 43.2 ms; the frame rate governor lowers them
when needed. This laptop chip's clock varies by up to 2x, so compare rows only when the first pass time (ids)
matches. The CPU renderer takes about 0.4 s for the same frame with 4 edge rays, on 8 threads.

At 1920x1080 on the same chip, against a 9-sample antialiased picture, at depth 2:

| Drawn size | 4 edge rays | 1 edge ray |
|---|---|---|
| 1 | 54.6 ms, 35.6 dB | 16.8 ms, 31.9 dB |
| 0.83 | 35.6 ms, 34.4 dB | 13.9 ms, 31.9 dB |
| 0.67 | 25.2 ms, 32.9 dB | 11.7 ms, 30.8 dB |

An NVIDIA RTX 2070 Super, without using its ray tracing hardware, traces every pixel at 1280x720 in 1.4 ms. With 4
edge rays it takes 6.2 ms at 1920x1080 and 17.1 ms at 3840x2160.

## Amiga

`amiga/` holds a 20-tree, integer-only version for 680x0, with its inner loop in assembly. `ctest` builds it for the
PC and checks it against exact maths. `forest` is the AGA program: 256 colours, triple buffered, 68020 or better,
Kickstart 3.0 or later. On Linux, with python3 and `gcc-m68k-linux-gnu`, after running the PC version:

    sh amiga/build.sh build/tables.bin

Run `forest` from the Amiga shell to time all three sizes, write `forest.txt` and then walk. `forest 1` (160x100),
`forest 2` (256x160) and `forest 3` (320x200) walk at once. `forest 4` picks the largest size that holds 6 frames a
second, and `forest 4 9` the largest that holds 9. Right mouse button changes size, left quits.

P saves the picture in the current folder as `forest-001.iff` and so on, a 256-colour IFF ILBM without the frame counter.
Shift+P first draws it again at 640x400 with every tree pixel traced, which takes about 2 seconds on the A4000/68040 and
14 on the A1200. The files put the Copper's sky into palette entries the forest leaves free, within 1/255 of the screen.

On Windows with Amiga Forever, `amiga\winuae\a1200.cmd`, `a4000-030.cmd` and `a4000-040.cmd` run the built
`build\amiga\forest` at 320x200 on those emulated machines. Arguments go to `forest`: `a1200.cmd 1`, `a4000-040.cmd "4 9"`.

Mean frames per second shown over 8 views, in WinUAE:

| Emulated machine | 160x100 | 256x160 | 320x200 |
|---|---|---|---|
| A1200, 68020 14 MHz, fast RAM | 4.1 | 2.2 | 1.6 |
| A4000, 68030 | 7.4 | 4.0 | 2.9 |
| A4000, 68040 | 12.8 | 7.1 | 5.1 |

The sky is a single colour, which the Copper changes on every screen line. The ornaments reflect sky and floor but no
trees, and do not appear in the trees' reflections.

Trees are traced on every 8th row and every second pixel first. The pixels between are filled where both sides match,
and traced where they differ, which takes about a fifth of the rays for nearly the same picture. Along a row, most
reflected rays are interpolated between exact ones.

WinUAE was set to 25 MHz for the 68030 and 68040 but timed instructions as if at about 28 MHz, so expect roughly 12%
less at 25 MHz. Its 68040 timing is approximate. Not yet run on a real Amiga.

## Known limits

- No CSG yet. At most 2040 objects, and 4 per grid cell.
- After the first glass surface on a path, further glass reflects only the average view.
- Hard shadows. Glass casts a plain grey shadow, with no caustics.
- Gift-wrap patterns are not filtered, so distant presents rely on edge rays and antialiasing.
- Flying the free camera inside an object makes it vanish.

## Credits

The Juggler's spheres come from `robot.dat` in Eric Graham's 1987 Amiga ray tracer, used with his permission:
https://github.com/AlphaPixel/Eric-Graham-1987-Juggler-Raytracer-1.0
