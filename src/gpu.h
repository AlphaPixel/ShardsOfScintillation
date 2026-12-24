// API-neutral GPU layer. One backend is linked in, chosen by SHARDS_GPU in CMake.
// Only features shared by Vulkan, SDL3 GPU, OpenGL and Metal: no compute, no storage images.
#pragma once
#include <string>
#include <cstddef>
#include <cstdint>
#include <vector>

struct SDL_Window;
union SDL_Event;

namespace gpu {

enum class Fmt { Screen, R16UI, RGBA16UI, RGBA16F, D32 };
using Tex = uint32_t;
using Pipe = uint32_t;
constexpr Tex NO_TEX = 0, SCREEN = 1; // SCREEN is the window, or an offscreen image when headless

struct Shader { const uint32_t* code; size_t bytes; };
struct Slice { uint32_t offset = 0, size = 0; };

// Draws `instances` copies of `verts` generated vertices into one target. Uniform blocks bind at 0-1, textures at 2-4.
struct Pass {
    Tex color = NO_TEX, depth = NO_TEX;
    int w = 0, h = 0;
    Pipe pipe = 0;
    Slice uniforms[2];
    Tex tex[3] = {};
    int verts = 3, instances = 1;
    bool keep = false; // draw over the targets' existing contents instead of starting fresh
};

bool init(SDL_Window* window, int w, int h, bool validate, bool vsync); // window == nullptr: headless
inline std::string wanted; // set before init: use the GPU with this in its name
void shutdown();
Tex texture(int w, int h, Fmt fmt, const void* pixels = nullptr);
void release(Tex);
// Plain: no depth. Solid: depth test, back faces culled. Mask: depth test, no culling. Nearer is greater; cleared is 0.
enum class Mode { Plain, Solid, Mask };
Pipe pipeline(Shader vs, Shader fs, Fmt color, Mode mode);

bool begin_frame(int& w, int& h); // false: nothing to draw to right now (minimised)
Slice uniform(const void* data, size_t bytes);
void pass(const Pass&);
void end_frame(); // draws Dear ImGui (windowed only) and presents
void ui_new_frame();
void ui_event(const SDL_Event&);

const std::vector<float>& pass_ms(); // GPU time of each pass in the most recently finished frame
std::vector<uint8_t> read(Tex);      // RGBA8, opaque. Between frames, from a texture of Fmt::Screen or, if headless, SCREEN
int error_count();                   // validation errors so far
const char* device_name();

}
