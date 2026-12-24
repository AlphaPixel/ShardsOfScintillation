# How Shards of Scintillation works

This guide follows a frame from start to finish, first on the PC and then on the Amiga, and explains each
optimization that makes it fast enough. It ends with [ideas that did not work](#what-did-not-work) and
[which Amigas can run it](#which-amigas-can-run-it).

- [The problem](#the-problem)
- [The PC version](#the-pc-version)
  - [The scene](#the-scene)
  - [A frame, pass by pass](#a-frame-pass-by-pass)
  - [Exact shapes](#exact-shapes)
  - [The floor grid](#the-floor-grid)
  - [Groups](#groups)
  - [Following a path](#following-a-path)
  - [Tracing fewer rays](#tracing-fewer-rays)
  - [Keeping reflections clean](#keeping-reflections-clean)
  - [Holding the frame rate](#holding-the-frame-rate)
  - [One source, two renderers](#one-source-two-renderers)
- [The Amiga version](#the-amiga-version)
  - [Numbers](#numbers)
  - [Baked tables](#baked-tables)
  - [Drawing a tree without intersecting it](#drawing-a-tree-without-intersecting-it)
  - [Reflected rays](#reflected-rays)
  - [Tracing where the picture changes](#tracing-where-the-picture-changes)
  - [Floor, sky and ornaments](#floor-sky-and-ornaments)
  - [Assembly](#assembly)
  - [Getting it on screen](#getting-it-on-screen)
- [What did not work](#what-did-not-work)
- [Checking that it is right](#checking-that-it-is-right)
- [Which Amigas can run it](#which-amigas-can-run-it)

## The problem

The look comes from late-80s ray tracers: perfectly smooth spheres and cones, chrome, glass, tinted metal and a
gingham floor. Those programs took minutes or hours per picture. Here the camera walks through the scene at 60 frames
a second, on a laptop chip with no ray tracing hardware.

At 1920x1080 there are two million pixels. Most of them show a mirror, a mirror seen in a mirror, or a floor that may
be in shadow, so each needs several rays, and a naive ray must be tested against all 1429 objects. That is billions of
intersection tests per frame. The work divides into three questions, and nearly everything below answers one of them:

1. **How cheap is one test?** Exact but carefully ordered maths, so most tests end early.
2. **How few tests does a ray need?** A grid, so that a ray meets only the objects near it.
3. **How few rays does a frame need?** Polygons for what the eye sees directly, and blending where reflections are
   smooth.

An early plan was to bake reflections into textures with spherical harmonics. Those suit soft lighting, but a set small
enough to store cannot hold a sharp reflection: at one point on a chrome surface, degree 3 scored 15 dB against the
true picture, which is a blur. Tracing exactly, and making that cheap, turned out better.

## The PC version

### The scene

`src/scene.h` builds everything from a fixed random seed, so every run has the same forest: 697 evergreens, chrome and
glass spheres, presents, snowmen, ornaments, tree toppers and the Juggler. The camera follows a closed path that the
builder keeps clear of objects.

An object is 32 bytes: a centre and radius, three shape parameters, and a packed word for shape, material and colour.
Up to 2040 of them fit in one 64 KB uniform block, which every GPU of interest supports. That avoids storage buffers
and usually puts the data in faster memory.

There are six shapes. Spheres, trees (a cone on a cylinder), boxes and octahedra are visible. Groups and bounds are
invisible helpers, described [below](#groups).

### A frame, pass by pass

`Renderer::draw` in `src/app.cpp` runs up to five passes:

| Pass | Shader | Output |
|---|---|---|
| 1. ids | `proxy.vert`, `gbuf.frag` | which object and part each pixel shows, and its depth |
| 2. sparse rays | `rays.frag` | traced light for a thinned-out set of pixels |
| 3. blend | `blend.frag` | finished pixels wherever the sparse rays agree |
| 4. trace | `shade.frag` | the remaining pixels, traced properly |
| 5. resolve | `resolve.frag` | antialiasing or enlarging, and gamma |

**The first hit needs no ray search.** Rasterizing is what a GPU does best, so pass 1 draws a coarse hull of 8 sides
round each object, slightly too big. The pixel shader then intersects the *exact* shape inside. If the ray misses, the
pixel is discarded, so outlines are mathematically smooth however close you get. The hull has no vertex buffer: the
vertex shader makes its corners from the vertex number.

Only an id is stored, in 16 bits per pixel. Later passes work out the hit point again from the id, which costs one
intersection and is cheaper than writing and reading positions and normals. Sky and floor are never drawn at all: a
pixel with no object is floor if its ray points down, and sky otherwise.

Depth is reversed (near is 1, infinity is 0), which keeps floating-point depth accurate at any distance.

### Exact shapes

All geometry is in `src/shaders/scene.glsl`. The textbook formulas work, but these changes make them faster or keep
them accurate:

- **Spheres** use the offset perpendicular to the ray instead of the usual `b*b - 4ac`. The textbook form subtracts
  two huge, nearly equal numbers when the sphere is far away, which shows up as noise in reflections.
- **Rays never start inside a sphere,** so only the nearer root is needed. Glass is
  [crossed in one step](#following-a-path).
- **Trees** first test the vertical cylinder round the canopy. That gives the stretch of ray that could matter, and most
  trees are rejected there: missed sideways, behind something nearer, or passed over the top.
- **Tree parts are skipped.** The trunk and the canopy's underside are tested only if the ray gets low enough inside
  that cylinder.
- **Values are stored ready to use.** A tree holds its cone slope, and a box its turn already divided by its size, so
  there is no division or trigonometry per test.
- **Boxes and octahedra** are both sets of slabs. Once scaled, an octahedron is just `|x| + |y| + |z| = 1`, which is
  four pairs of parallel planes.

Storing values and skipping parts, together with the tighter grid cells described next, made full tracing 7 to 13%
faster.

### The floor grid

This is the most important optimization. Everything stands on a floor, so the scene is nearly flat and does not need a
3D structure. `add` in `src/scene.h` divides the floor into 40x40 square cells of 2 m, and each cell lists up to four
objects standing in it.

A ray walks from cell to cell in the order it crosses them, testing only the objects listed, and stops at the first
cell whose hit lies inside it. This is a two-dimensional version of the classic grid walk (a DDA): one comparison and
one addition per step.

Details that matter:

- **It is tiny.** Four 16-bit numbers per cell makes 12.8 KB, one texel per cell. A whole neighbourhood fits in the
  texture cache.
- **Height is clipped first.** A ray that rises above the tallest object leaves the grid at once. Most reflections off
  tall cones go up into the sky, so they take only a few steps.
- **Round footprints are tested against square cells,** so a tree is not listed in a corner cell that it never reaches.
- **Repeats are skipped.** A wide tree stands in several cells, so the ray remembers the last four objects it tested.
- **The floor is a formula,** not an object, and gives the walk an end point from the start.

With the grid, the CPU renderer draws a 640x360 frame of this scene in 0.09 s. Testing every object instead takes
3.8 s, about 44 times as long.

### Groups

Ornaments, snowmen and the Juggler are made of many small spheres, and would overflow the four places in a cell. Each
is a *group*: one grid entry, an invisible cylinder, with its parts stored elsewhere. A ray tests the parts only if it
passes through the cylinder.

Two refinements avoid testing every part:

- **Ornaments are evenly spaced in height,** in a spiral. From the heights at which the ray enters and leaves the
  cylinder, the shader calculates which ornaments it could meet and jumps straight to them.
- **The Juggler has bounds.** His head, body, arms and legs each follow an invisible sphere in the list. A ray that
  misses the bound skips the whole limb.

The Juggler's balls move, but his cylinder has room for their whole flight. The grid therefore never changes, and
animating him costs three small writes per frame.

### Following a path

`traced` in `scene.glsl` follows a ray through its reflections. It has several tricks of its own:

- **A single search loop.** Reflections, refractions and shadows all go through one loop with one call to the grid walk.
  The obvious way, with a separate call for shadows, makes the compiler copy the largest function in the shader, and ran
  far slower.
- **Glass without a stack.** At a glass surface light splits in two, which normally needs recursion. Here the refracted
  ray continues, and the first reflected ray is saved for afterwards. Later glass on the same path reflects only an
  average view. That is one saved ray in place of a tree of them.
- **Glass spheres in one step.** A ray inside a solid sphere always leaves by a known chord, so entering, crossing and
  leaving is a formula with no search. Colour deepens with the length of the chord.
- **One material per hit.** Gift wrap mixes metal and matte paper, but the pattern chooses one of them at each point. A
  ray never has to follow both.
- **Faint paths stop,** once they would contribute less than 1%.
- **Paths end in an average.** At the depth limit, plain sky would leave bright holes in the reflected forest. At
  startup the program traces 600 rays for each of 32 heights of view and stores the average colour. A path that stops
  takes the average for its direction. With this, 2 bounces look almost like 5, and the default could drop from 5 to 3.

### Tracing fewer rays

![The forest with most pixels tinted blue, and red along the edges in reflections](traced.webp)

*"Show traced pixels" with the default settings. One ray was enough for the blue pixels. Only the red ones, about 16%
of this picture, are traced again with several rays.*

A reflection in a smooth cone is mostly smooth itself. So the renderer traces a sparse set of pixels first (pass 2),
then decides for every pixel whether that was enough (pass 3):

1. Take the nearest four sparse rays. Use only those that started on the *same object and part*, so that colours never
   leak across outlines.
2. If all four exist and agree, blend them. The pixel is finished.
3. If they disagree, there is an edge in the reflection. Leave the pixel for pass 4.

The Sharpness setting decides what counts as disagreeing, relative to brightness.

Ray density sets how sparse pass 2 is. At 0.5 it traces one pixel in four. At the default of 1 every pixel gets its own
ray and nothing is blended, but the same comparison with the neighbours still finds the pixels that need
[several rays](#keeping-reflections-clean).

Two things keep the result crisp. The *floor pattern and matte colours are not part of the blend*: for those surfaces
the sparse rays carry only sunlight, and the colour is calculated for every pixel. And outlines come from pass 1, at
full resolution.

**The depth buffer does the bookkeeping.** Pass 3 writes depth only where it finishes a pixel. Pass 4 draws one big
triangle with early depth testing, so the GPU skips finished pixels before running any shader. The expensive shader
runs only where it is needed, and cheap pixels never wait beside expensive ones.

### Keeping reflections clean

A cone squeezes a wide slice of forest into a few pixels, so reflected trees become slivers thinner than a pixel. One
ray can only say hit or miss, and the slivers sparkle as you walk.

Pass 4 already runs exactly where neighbours disagree, which is where slivers are. So it averages several *edge rays*
spread evenly over the pixel. Against a picture with 16 samples per pixel, measured on an earlier version of the
scene:

| Method | GPU time | Similarity |
|---|---|---|
| 1 ray | 6.0 ms | 32.9 dB |
| 4 edge rays | 16.2 ms | 37.4 dB |
| 8 edge rays | 23.1 ms | 38.2 dB |
| 2x2 antialiasing everywhere | 25.4 ms | 40.8 dB |

Four rays give most of the benefit, so that is the default. An edge ray that slips past the outline is ignored, since
outlines are the antialiasing setting's job.

The floor needs no extra rays at all. Each path tracks how wide it has spread, and the gingham is averaged over that
width with a formula, so it fades smoothly into the distance, in reflections too.

### Holding the frame rate

The `Governor` in `src/app.cpp` compares each frame's GPU time with 90% of the time available, and moves a single
quality value up or down. Settings give way in order of how little they are missed:

1. edge rays and ray depth
2. antialiasing, then the size of the picture drawn, down to two-thirds
3. ray density, then sharpness

Quality falls quickly and rises slowly. Changes of size are visible, so going back up waits for lasting room, and waits
twice as long after each step down. Without that, the picture would flicker between two sizes.

A smaller picture is enlarged with a slightly sharpened cubic filter. Its result is limited to the range of the four
nearest pixels, which prevents the halos that sharpening usually adds.

Vsync uses the *mailbox* mode where it is available. The usual mode dropped to 30 frames a second on a laptop whose
screen is wired to the other GPU.

### One source, two renderers

`scene.glsl` is written in the common part of GLSL and C++. The GPU gets it as a shader, and the CPU renderer and the
self-test include it as C++ through the GLM library. There is one copy of the maths to optimize and test, and the two
renderers can check each other. The CPU renderer hands out rows to a thread per core.

`src/gpu.h` is a small layer that uses only what Vulkan, SDL3 GPU, OpenGL and Metal have in common: no compute shaders
and no storage images. A test fails if any Vulkan name leaks out of `src/gpu_vulkan.cpp`.

## The Amiga version

The Amiga version, in `amiga/`, shares the idea but none of the code. A 14 MHz 68020 manages about
half a million multiplies a second, roughly a millionth of what even a laptop GPU does, and has no floating point. The scene is therefore smaller: 20
mirrored trees with six chrome ornaments each, a gingham floor with shadows, and a sky. Trees reflect trees, which
reflect floor or sky.

### Numbers

Everything is a whole number, scaled to use 16 bits well:

- **Positions** use 2048 units per metre. The world repeats every 32 m, which is exactly 16 bits, so wrapping costs
  nothing.
- **Directions** use 16384 for 1.0.
- **Multiplies** are 16 by 16 bits giving 32. That is the 68000's native multiply, and the cheapest on every later chip.
- **Scaling back** by 14 bits is done as two additions and a swap of the register's halves, because shifting by many
  bits is slow on a 68000.

**There are no colours at run time.** The 256-colour palette is 8 tints of 32 base colours. "This sky shade seen in a
green tree" is the base number combined with the tint number by a single OR.

### Baked tables

`amiga/pc.cpp` calculates everything it can in floating point on the PC, once, and writes `tables.bin` (108 KB):

- **The floor**, 256x256 texels, with the shadows already in it. No shadow rays are ever traced.
- **Nearby-tree lists.** For each tree and each of 64 directions, which other trees a reflected ray could meet, nearest
  first. The average is 2.1 trees instead of 19, and the first hit ends the search. With only 20 trees the lists are
  small, which is why they win here and lose on the PC.
- **Reciprocals, inverse square roots, sines and arc cosines,** to avoid slow divides.
- **The sky's shade** for each angle of rise, and the reflection in a chrome ball.

### Drawing a tree without intersecting it

This is the key trick. From any viewpoint, a cone is a fan of straight lines from its tip, and along each line the
surface normal is constant. So for each tree, once per frame, the program:

1. finds which part of the cone faces the eye
2. spreads 32 to 128 lines across it, depending on its size on screen
3. works out each line's normal and direction

Along a row of pixels, moving one pixel right moves a fixed distance across those lines. The normal comes from a table
lookup, and the point on the cone from another lookup and a few multiplies. No quadratic is solved and no square root
is taken for any pixel.

Trees are drawn nearest first, and a pixel already drawn is never touched again. Hidden pixels cost almost nothing.

### Reflected rays

From the surface point and normal, each reflected ray:

1. picks its list of nearby trees from its direction
2. rejects each tree that it passes beside, *after only two multiplies*
3. on a hit, estimates the second bounce's direction and colours it as sky or distant floor
4. otherwise reads the sky or floor table

Rearranging the maths so that step 2 comes first saved more than rewriting the whole loop in assembly did.

**Most rays are interpolated.** Along a row, reflected rays change smoothly, so an exact one is calculated only every
8 pixels in the middle of a tree, and more often near the sides, where the cone curves away. The rays between are
stepped with three additions, because pairs of 16-bit values share a 32-bit register. Every ray still searches for its
own hit, so reflected edges stay sharp.

### Tracing where the picture changes

The PC version's blending idea fits even better here, since colours are just palette numbers: two pixels either match
or they do not.

1. Trace each tree on every 8th row, and on every second pixel of that row.
2. Fill the pixels between where both sides match. Trace those where they differ.
3. Go back for the rows halfway between, and again, until every row is done. A pixel whose neighbours above and below
   match is copied.

Neighbouring shades of sky count as matching. At 320x200 this traces about 3,300 rays per frame instead of 16,300, and
nearly doubled the speed of the whole program. Against exact maths, 1.7% of pixels are visibly different, compared with
1.4% when every tree pixel is traced.

Rays are collected in a queue, and up to about a thousand are traced per call. That saves setting up registers for every
short run.

### Floor, sky and ornaments

- **Floor:** a straight line through the floor texture for each row. The position is kept in two registers arranged so
  that each one's carry feeds the other. Each pixel takes two additions and two moves to find its texel.
- **Beyond 15 m** the floor is a single haze colour, written four pixels at a time.
- **Sky:** colour 0, which is also what an empty screen contains, so drawing the sky costs nothing. The Copper, the
  chip that changes display settings in step with the beam, gives colour 0 a new shade on every line. The result is a
  smoother gradient than the palette could hold.
- **Ornaments** look up their reflection in a 16x16 picture of a chrome ball. They reflect floor and sky but no trees.

### Assembly

Five routines are hand-written: the ray loop, the exact ray, the floor, the filling between rows, and the screen
conversion. Each drawing routine also exists in C, and must produce exactly the same bytes.

Assembly gained less than you might expect. On the ray loop it was worth 3 to 6% on the 68030 and 68040, since the
compiler was already good and nobody can make a multiply instruction faster. It gained about 20% on the 68000, and up
to twice the speed on the floor, where the add-with-carry trick has no equivalent in C.

### Getting it on screen

An Amiga stores each of a pixel's 8 bits in a separate *bitplane*. The renderer writes one byte per pixel, so each frame
must be converted:

- **Masked swaps** exchange groups of bits between registers, handling 32 pixels at a time entirely in registers.
- **Unchanged blocks are skipped.** If 32 pixels are all one colour, and that screen buffer already shows that colour
  there, nothing is written. This is mostly sky.
- **At 160x100** each pixel is doubled during conversion, and the Copper shows each line twice for free.
- **Three screen buffers** let drawing continue at once, with no wait for the display to refresh.

**Without AGA there is a second display.** It turns palette numbers into 32-bit colours through a 256-entry table,
repeats pixels to fill a 640x400 window, and gives the sky its own shade on each line, as the Copper would. The graphics
card's library (`cybergraphics.library`, or else `Picasso96API.library`) copies the result to the window. Everything
before that step is the same code.

On the emulated 68030, assembly cut conversion from 34 to 13 ms per frame at 160x100, and from 64 to 51 ms at 320x200.

## What did not work

| Idea | Why it was dropped |
|---|---|
| Spherical harmonics for reflections | Too blurry for chrome at any practical size |
| Baked lists of visible objects on the PC | Great with 128 spheres, but a full table for the forest needs about 255 MB. Smaller per-tree lists need 3 MB, and test 8.0 objects per ray against the grid's 9.6 |
| Fading fine reflections to an average colour | Less accurate at every setting tried |
| Reusing sparse rays when each edge pixel gets one ray | Finding the ray cost more than tracing it again |
| Ray tracing hardware | Not tried. It is fastest with triangles, which would bring back facets, and the grid leaves little to save in this scene. It should pay off with many thousands of objects |
| Repeating whole rows on the Amiga | 10 to 20% faster than the current method, but visibly worse |
| A 68882 FPU | Not tried. By published timings, a 68882 addition is slower than the 68030's integer multiply |

## Checking that it is right

Optimizations are only worth having if the picture stays correct. `ctest` runs three tests:

- **`selftest`** fires 100,000 random rays with and without the grid, and requires the same hits and shadows. It checks
  that hits lie on the exact surfaces, that normals face the ray, and that no group's part leaves its cylinder.
- **`api_neutral`** keeps Vulkan out of everything but its backend.
- **`amiga_forest`** compares the integer renderer with floating-point maths over 40 views at each size, and reads the
  saved IFF pictures back.

`shards --bench` measures speed and picture error together, so a setting that is fast because it is wrong stands out.

## Which Amigas can run it

**One program covers every machine that can show it.** It is built for the 68020, and also runs on the 68030, 68040 and
68060. Separate builds would probably gain little, since much of the time goes on multiplies that every build would
need. It needs no FPU, so the cheaper LC and EC chips should work too.

On a real 68060, a handful of 64-bit multiplies in the frame counter and timing code are emulated by `68060.library`, which 68060
systems install anyway. The drawing code uses none.

A 68000 would need its own build and a different display routine, because 68000 machines have no AGA graphics. The drawing
code can be compiled for one, but at an estimated half a frame a second at 160x100, there is little point.

| System | Runs? |
|---|---|
| Kickstart 1.x and 2.x | No. The program exits with return code 20. AGA machines came with 3.0 anyway |
| Kickstart 3.0, 3.1, 3.2 | Yes, tested in WinUAE |
| AROS for 68k (2022-11-28 ROM) | Yes, tested in WinUAE as an A1200 |
| AROS for PCs and other processors | No. It cannot run 68k programs directly |
| MorphOS | Yes, in a window. Tested with 3.22 in QEMU |
| AmigaOS 4 | It should, in a window, but this is untested |
| Amigas with a graphics card | Yes, in a window, with Kickstart 3.0 and 15-bit colour or better. Tested with Picasso96 in WinUAE |
| Amigas with ECS and no graphics card | No. The program says what it needs and exits |

The 68060, 3.0, 3.2 and AROS were tested for running and drawing correctly at 160x100, not for speed.

**PowerPC** machines run the 68k program: AmigaOS 4 and MorphOS both translate 68k code as it runs. A native build would
be faster, but needs its own compiler and a C replacement for each assembly routine that has none. PowerPC accelerators
for classic Amigas are rare, and would need a further port to their own system software.
