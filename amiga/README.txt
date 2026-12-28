Shards of Scintillation for the Amiga

A walk through a 20-tree forest of raytraced mirrored evergreens, in integer
maths and 68k assembly. One program, "forest", runs on:

- AGA Amigas, 68020 to 68060, Kickstart 3.0 or later: full screen
- MorphOS, AmigaOS 4 and Amigas with a graphics card: a 640x400 window on a
  Workbench with 15-bit colour or better

Tested only in emulators so far, and not at all on AmigaOS 4. Reports from
real machines are very welcome.

Run it from a Shell. If it is "not executable", first run:
  protect forest rwed

  forest      time all three sizes, write forest.txt, then walk
  forest 1    walk at 160x100, pixels doubled to cover 320x200
  forest 2    walk at 256x160, not enlarged, so with a border (window: 320x200)
  forest 3    walk at 320x200 (window: 640x400)
  forest 4    pick the largest size that holds 6 frames a second (window: 25);
              a fast machine ends up at the size of forest 3
  forest w    use the window even on an AGA Amiga; needs a 15-bit Workbench

In the window every size is enlarged to fill it.

  Right mouse button   change size
  Left mouse button    quit (window: close gadget or Esc)
  P                    save the picture as forest-001.iff and so on
  Shift+P              draw it again at 640x400 in full quality, then save it

Source and guide: https://github.com/AlphaPixel/ShardsOfScintillation
MIT licence, copyright (c) 2026 AlphaPixel LLC: see LICENSE.
