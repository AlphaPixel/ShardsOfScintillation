# Shards of Scintillation

A real-time walk through late-80s raytracing candy: a gingham floor, chrome and glass spheres, and a
forest of mirrored evergreens, at eye height, on hardware with no ray tracing support.

![The forest](docs/forest.png)

## How it works

1. **First hit: polygons.** Each object is drawn as a coarse hull. The pixel shader intersects the exact
   sphere, cone or cylinder inside it, so outlines are never faceted.
2. **Secondary rays: exact, through a floor grid.** Reflection, refraction and shadow rays step through a
   40x40 grid of 2 m cells and test only the objects standing in each one.
3. **Fewer rays, blended.** Below full ray density, rays are traced from a sparse set of pixels and the
   rest blend the nearest rays that started on the same surface. Where those disagree, the pixel is
   retraced with several rays spread over it, which keeps
   edges crisp and stops thin reflections sparkling. Floor pattern and outlines are always full resolution.
4. **Holding the frame rate.** The app watches GPU time and lowers edge rays, ray density, sharpness and then
   antialiasing to stay on target, and raises them again when there is room.

`src/shaders/scene.glsl` holds all geometry and shading. It is compiled as GLSL for the GPU and as C++ for
the self-test. `src/gpu.h` is API-neutral; `src/gpu_vulkan.cpp` is the only backend so far.

## Build

Needs CMake 3.25+, Ninja, a C++20 compiler, vcpkg with `VCPKG_ROOT` set, and a Vulkan 1.3 driver.
On Windows, use a Visual Studio x64 developer prompt.

    cmake --preset default
    cmake --build --preset default
    ctest --preset default

Use the `validation` preset to build the Vulkan validation layer as well (slow), then run with `--validate`.
Point the loader at it first: set `VK_ADD_LAYER_PATH` to the full path of `build/vcpkg_installed/x64-windows/bin`.

## Run

    build/shards                                       walk through the forest
    build/shards --shot out.png --size 1920x1080 --aa 2    render a still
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

Intel Iris Plus (i7-1065G7), 1280x720, 710 objects, idle machine, one ray per retraced pixel, `--bench --time 6`:

| Setting | GPU time | Pixels visibly off |
|---|---|---|
| Every pixel traced | 5.3 ms | reference |
| The same without the grid | 125.4 ms | 0% |
| Density 0.50, sharpness 0.7 | 5.1 ms | 0.4% |
| Density 0.25, sharpness 0.7 | 4.2 ms | 0.6% |
| Density 0.25, sharpness 0.3 | 3.5 ms | 2.6% |
| Density 0.25, sharpness 0.0 | 1.9 ms | 9.7% |

This laptop chip slows by about 1.6x under sustained load, so compare rows only when the first pass
time (ids) matches.

Edge rays, measured against 16 samples per pixel (`--time 6`):

| Setting | GPU time | Similarity |
|---|---|---|
| 1 ray per pixel | 6.0 ms | 32.9 dB |
| 2 edge rays | 10.0 ms | 34.7 dB |
| 4 edge rays (default) | 16.2 ms | 37.4 dB |
| 8 edge rays | 23.1 ms | 38.2 dB |
| 1 ray, 2x2 antialiasing | 25.4 ms | 40.8 dB |

## Known limits

- Trees and spheres only; no CSG yet. At most 1300 objects and 4 per grid cell.
- After the first glass surface on a path, further glass reflects only the sky.
- Hard shadows. Glass casts a plain grey shadow, with no caustics.
- Flying the free camera inside an object makes it vanish.
