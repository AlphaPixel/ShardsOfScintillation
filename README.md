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
4. **Holding the frame rate.** The app watches GPU time and lowers edge rays, ray density, sharpness and then
   antialiasing to stay on target, and raises them again when there is room.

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

| Setting | Panel and option | Meaning |
|---|---|---|
| Ray depth | `--depth` | reflections and refractions followed per ray |
| Antialiasing | `--aa` | samples per pixel side; 2 means 4 samples |
| Ray density | `--density` | secondary rays per sample, along each side |
| Sharpness | `--sharpness` | 0 always blends, 1 retraces wherever neighbours differ at all |
| Edge rays | `--edge-rays` | rays averaged in each retraced pixel |

Drag to look, Space to leave the path (then WASD, Q and E), Tab hides the panel, F11 is full screen.
"Show traced pixels" paints blended pixels blue and exactly traced ones red.

## Speed

Intel Iris Plus (i7-1065G7), 1280x720, 1429 objects, idle machine, one ray per retraced pixel, `--bench --time 6`:

| Setting | GPU time | Pixels visibly off |
|---|---|---|
| Every pixel traced | 8.4 ms | reference |
| Density 0.50, sharpness 0.7 | 8.6 ms | 0.5% |
| Density 0.25, sharpness 0.7 | 6.9 ms | 0.8% |
| Density 0.25, sharpness 0.3 | 5.7 ms | 3.1% |
| Density 0.25, sharpness 0.0 | 2.7 ms | 12.1% |

With 2, 4 (default) and 8 edge rays a frame takes 21.7, 28.0 and 44.6 ms; the frame rate governor lowers them
when needed. This laptop chip's clock varies by up to 2x, so compare rows only when the first pass time (ids)
matches. The CPU renderer takes about 0.4 s for the same frame with 4 edge rays, on 8 threads.

## Amiga

`amiga/` holds a 20-tree, integer-only version for 680x0, with its inner loop in assembly. `ctest` builds it for the
PC and checks it against exact maths. `forest` is the AGA program: 256 colours, double buffered, 68020 or better,
Kickstart 3.0 or later. On Linux, with python3 and `gcc-m68k-linux-gnu`, after running the PC version:

    sh amiga/build.sh build/tables.bin

Run `forest` from the Amiga shell to time every mode, write `forest.txt` and then walk; `forest 1` to `forest 4`
walk at once. Right mouse button changes mode, left quits.

Mean frames per second over 8 views, drawing plus conversion to bitplanes, in WinUAE:

| Emulated machine | 160x100 reusing rows | 160x100 | 320x200 reusing rows | 320x200 |
|---|---|---|---|---|
| A1200, 68020 14 MHz, fast RAM | 4.0 | 2.0 | 1.5 | 0.6 |
| A4000, 68030 | 7.1 | 3.6 | 2.6 | 1.2 |
| A4000, 68040 | 13.4 | 6.8 | 4.8 | 2.1 |

"Reusing rows" traces trees on one row in four and repeats their colours below, since cones stretch reflections
downwards. Outlines and floor stay at full resolution. Along a row, most reflected rays are interpolated between exact ones.

WinUAE was set to 25 MHz for the 68030 and 68040 but timed instructions as if at about 28 MHz, so expect roughly 12%
less at 25 MHz. Its 68040 timing is approximate. Not yet run on a real Amiga.

## Known limits

- No CSG yet. At most 2040 objects, and 4 per grid cell.
- After the first glass surface on a path, further glass reflects only the sky.
- Hard shadows. Glass casts a plain grey shadow, with no caustics.
- Gift-wrap patterns are not filtered, so distant presents rely on edge rays and antialiasing.
- Flying the free camera inside an object makes it vanish.

## Credits

The Juggler's spheres come from `robot.dat` in Eric Graham's 1987 Amiga ray tracer, used with his permission:
https://github.com/AlphaPixel/Eric-Graham-1987-Juggler-Raytracer-1.0
