#include "gpu.h"
#include "scene.h"

#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <imgui.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push, 0)
#define STBI_MSC_SECURE_CRT
#endif
#include <stb_image_write.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "blend.frag.h"
#include "full.vert.h"
#include "gbuf.frag.h"
#include "proxy.vert.h"
#include "rays.frag.h"
#include "resolve.frag.h"
#include "shade.frag.h"

using shared::F;
using glm::vec3;
using glm::vec4;

struct Settings {
    int depth = 5;          // reflections/refractions followed per ray
    int samples = 1;        // antialiasing: samples per pixel side, so 2 means 4 samples
    float density = 1.f;    // secondary rays per sample, along each side
    float sharpness = .7f;  // 0: always blend neighbours, 1: trace every pixel
    int edge_rays = 4;      // rays averaged in each pixel where neighbours disagree
    bool gingham = true, shadows = true, brute = false, show_traced = false;
    float fov = 60.f;
};

struct Renderer {
    gpu::Pipe gbuf, rays, blend, shade, resolve;
    gpu::Tex grid, id = 0, depth = 0, ray = 0, img = 0;
    int w = 0, h = 0;

    Renderer() {
#define SPV(x) gpu::Shader{x, sizeof x}
        gbuf = gpu::pipeline(SPV(proxy_vert), SPV(gbuf_frag), gpu::Fmt::R16UI, gpu::Mode::Solid);
        rays = gpu::pipeline(SPV(full_vert), SPV(rays_frag), gpu::Fmt::RGBA16F, gpu::Mode::Plain);
        blend = gpu::pipeline(SPV(full_vert), SPV(blend_frag), gpu::Fmt::RGBA16F, gpu::Mode::Mask);
        shade = gpu::pipeline(SPV(full_vert), SPV(shade_frag), gpu::Fmt::RGBA16F, gpu::Mode::Mask);
        resolve = gpu::pipeline(SPV(full_vert), SPV(resolve_frag), gpu::Fmt::Screen, gpu::Mode::Plain);
#undef SPV
        std::vector<uint16_t> g;
        for (auto& c : shared::CELLS)
            for (int k = 0; k < 4; k++) g.push_back(uint16_t(c[k]));
        grid = gpu::texture(shared::GRID, shared::GRID, gpu::Fmt::RGBA16UI, g.data());
    }

    // Expects F's camera to be set. Call between begin_frame and end_frame.
    void draw(const Settings& s, int out_w, int out_h) {
        int nw = out_w * s.samples, nh = out_h * s.samples;
        if (nw != w || nh != h) {
            for (gpu::Tex t : {id, depth, ray, img}) gpu::release(t);
            w = nw; h = nh;
            id = gpu::texture(w, h, gpu::Fmt::R16UI);
            depth = gpu::texture(w, h, gpu::Fmt::D32);
            ray = gpu::texture(w, h, gpu::Fmt::RGBA16F);
            img = gpu::texture(w, h, gpu::Fmt::RGBA16F);
        }
        F.res = vec4(w, h, s.density, s.samples);
        F.eye.w = float(s.edge_rays);
        F.q = vec4(s.depth, s.sharpness, s.gingham, s.shadows);
        F.q2 = vec4(s.brute, 2.f * glm::length(vec3(F.up)) / float(h), s.show_traced, shared::object_count);
        gpu::Slice u0 = gpu::uniform(shared::OBJ, sizeof shared::OBJ), u1 = gpu::uniform(&F, sizeof F);
        gpu::pass({id, depth, w, h, gbuf, {u0, u1}, {}, 5 * 8 * 6, shared::object_count});
        const bool sparse = s.density < 1.f || (s.edge_rays > 1 && s.sharpness > 0.f);
        if (sparse) {
            gpu::pass({ray, 0, int(std::ceil(float(w) * s.density)), int(std::ceil(float(h) * s.density)), rays, {u0, u1}, {grid, id}});
            gpu::pass({img, depth, w, h, blend, {u0, u1}, {gpu::NO_TEX, id, ray}});
        }
        gpu::pass({img, depth, w, h, shade, {u0, u1}, {grid, id}, 3, 1, sparse});
        gpu::pass({gpu::SCREEN, 0, out_w, out_h, resolve, {u0, u1}, {img}});
    }
};

// Holds a GPU time budget by lowering edge rays, then ray density, then sharpness, then antialiasing. Raises them again
// when there is room; each failed attempt to restore antialiasing doubles the wait before the next.
struct Governor {
    float quality = 1.f;
    int cut = 0, low = 0, high = 0, wait = 120;
    void update(float ms, float budget, int samples) {
        if (ms <= 0) return;
        const float floor = .08f;
        quality = glm::clamp(quality * glm::clamp(std::pow(budget / ms, .3f), .9f, 1.04f), floor, 1.f);
        cut = glm::min(cut, samples - 1);
        low = quality <= floor && ms > budget ? low + 1 : 0;
        high = quality >= 1.f ? high + 1 : 0;
        if (low > 20 && cut < samples - 1) { cut++; low = 0; quality = .5f; wait = glm::min(wait * 2, 7200); }
        if (high > wait && cut > 0) { cut--; high = 0; quality = .25f; }
    }
    void apply(Settings& s) const {
        s.samples = glm::max(s.samples - cut, 1);
        s.edge_rays = 1 + int(float(s.edge_rays - 1) * glm::clamp(quality * 2.5f - 1.5f, 0.f, 1.f) + .5f);
        s.density *= glm::clamp(quality / .6f, .25f, 1.f); // edge rays are gone by .6
        if (s.density > .97f) s.density = 1.f;
        s.sharpness *= glm::min(quality * 4.f, 1.f);
    }
};

static float total_ms() {
    float t = 0;
    for (float m : gpu::pass_ms()) t += m;
    return t;
}

static std::vector<uint8_t> render_still(Renderer& r, const Settings& s, float t, int frames, std::vector<float>* ms) {
    std::vector<std::vector<float>> all;
    for (int i = 0; i < frames + 2; i++) {
        int w, h;
        if (!gpu::begin_frame(w, h)) continue;
        if (i >= 3) all.push_back(gpu::pass_ms()); // skip warm-up; results lag two frames
        float yaw; vec3 eye;
        scene::walk(t, yaw, eye);
        scene::aim(eye, yaw, 0, glm::radians(s.fov), float(w), float(h));
        r.draw(s, w, h);
        gpu::end_frame();
    }
    if (ms && !all.empty()) {
        ms->clear();
        for (size_t p = 0; p < all[0].size(); p++) {
            std::vector<float> v;
            for (auto& a : all) v.push_back(a[p]);
            std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
            ms->push_back(v[v.size() / 2]);
        }
    }
    return gpu::read_screen();
}

static int selftest() {
    using namespace shared;
    scene::build();
    int fails = 0;
    auto expect = [&](bool ok, const char* what) { if (!ok) { fails++; std::printf("FAIL: %s\n", what); } };
    int trees = 0;
    for (int i = 0; i < object_count; i++) trees += int(OBJ[i].b.x) == TREE;
    expect(trees > 150, "forest has trees");
    F.q = vec4(5, 1, 1, 1);
    std::mt19937 rng(7);
    auto rnd = [&](float a, float b) { return a + (b - a) * float(rng() >> 8) / 16777216.f; };
    int differ = 0, shadow_differ = 0, off_surface = 0, inward = 0, hits = 0;
    const int N = 100000;
    for (int i = 0; i < N; i++) {
        vec3 o(rnd(-45, 45), rnd(.05f, 9), rnd(-45, 45)), d;
        do d = vec3(rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)); while (dot(d, d) > 1 || dot(d, d) < .01f);
        if (i % 2) d.y *= .1f; // mostly level rays, as at eye height
        d = normalize(d);
        bool inside = false;
        for (int k = 0; k < object_count; k++) {
            vec4 a = OBJ[k].a;
            float top = int(OBJ[k].b.x) == SPHERE ? a.y + a.w : OBJ[k].b.z;
            inside |= std::hypot(o.x - a.x, o.z - a.z) < a.w && o.y < top;
        }
        if (inside) continue;
        float veil = 1;
        F.q2.x = 0; Hit g = closest(o, d, 0, veil);
        F.q2.x = 1; Hit b = closest(o, d, 0, veil);
        if (g.id != b.id || g.part != b.part || std::abs(g.t - b.t) > 1e-3f) differ++;
        vec3 at = o + d * std::min(g.t, 50.f), up(0, 1, 0);
        F.q2.x = 0; float lit_grid = sunlight(at, up);
        F.q2.x = 1; float lit_all = sunlight(at, up);
        shadow_differ += std::abs(lit_grid - lit_all) > 1e-4f;
        if (g.id < 2) continue;
        hits++;
        vec3 p = o + d * g.t, n = normal_at(g, p);
        const Obj& ob = OBJ[g.id - 2];
        float rr = std::hypot(p.x - ob.a.x, p.z - ob.a.z), err;
        if (int(ob.b.x) == SPHERE) err = length(p - vec3(ob.a)) - ob.a.w;
        else if (g.part == P_TRUNK) err = rr - ob.c.w;
        else if (g.part == P_BASE) err = p.y - ob.b.w;
        else err = rr - ob.a.w * (ob.b.z - p.y) / (ob.b.z - ob.b.w);
        off_surface += std::abs(err) > 2e-3f;
        inward += dot(n, d) > 1e-3f;
    }
    std::printf("%d objects (%d trees), %d rays, %d object hits: %d grid mismatches, %d shadow mismatches, %d off surface, %d inward normals\n",
                object_count, trees, N, hits, differ, shadow_differ, off_surface, inward);
    expect(hits > N / 10, "rays hit things");
    expect(differ == 0, "grid agrees with brute force");
    expect(shadow_differ == 0, "grid shadows agree with brute force");
    expect(off_surface == 0, "hits lie on the exact surface");
    expect(inward == 0, "normals face the ray");
    expect(std::abs(stripe(.5f, .1f) - 1) < 1e-4f && std::abs(stripe(1.5f, .1f)) < 1e-4f && std::abs(stripe(1.f, .5f) - .5f) < 1e-4f &&
           std::abs(stripe(.3f, 200.f) - .5f) < .01f, "filtered stripe averages correctly");
    int missed = 0;
    for (int i = 0; i < object_count; i++) { // straight down onto every object, just off its axis
        Hit h{FAR, SKY, P_BODY};
        isect(i, vec3(OBJ[i].a.x + .01f, 20, OBJ[i].a.z), vec3(0, -1, 0), h);
        missed += h.id != i + 2 || h.part != P_BODY;
    }
    expect(missed == 0, "vertical rays hit");
    float gap = 1e9f;
    for (int i = 0; i < 2000; i++) {
        vec3 p = scene::path(scene::LOOP_SECONDS * float(i) / 2000.f);
        for (int k = 0; k < object_count; k++) gap = std::min(gap, std::hypot(p.x - OBJ[k].a.x, p.z - OBJ[k].a.z) - OBJ[k].a.w * 1.09f);
    }
    std::printf("closest approach of the camera path: %.2f m\n", gap);
    expect(gap > .2f, "camera path stays clear of objects");
    return fails ? 1 : 0;
}

static int usage() {
    std::puts("shards [options]           walk through the scene\n"
              "  --shot FILE.png          render one image without a window\n"
              "  --bench                  time several quality settings without a window\n"
              "  --selftest               check the geometry code on the CPU\n"
              "  --size WxH --time SECONDS --depth N --aa N --density F --sharpness F --edge-rays N --fov DEGREES\n"
              "  --checker --no-shadows --brute --show-traced --validate --no-vsync --frames N (exit after N)");
    return 2;
}

int main(int argc, char** argv) {
    Settings s;
    std::string shot, mode;
    int w = 1280, h = 720, max_frames = 0;
    float time = 6;
    bool validate = false, vsync = true;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto val = [&]() -> const char* { if (i + 1 >= argc) std::exit(usage()); return argv[++i]; };
        if (a == "--shot") shot = val();
        else if (a == "--bench" || a == "--selftest") mode = a;
        else if (a == "--size") { if (std::sscanf(val(), "%dx%d", &w, &h) != 2) return usage(); }
        else if (a == "--time") time = float(std::atof(val()));
        else if (a == "--depth") s.depth = std::atoi(val());
        else if (a == "--aa") s.samples = std::atoi(val());
        else if (a == "--density") s.density = float(std::atof(val()));
        else if (a == "--sharpness") s.sharpness = float(std::atof(val()));
        else if (a == "--edge-rays") s.edge_rays = std::atoi(val());
        else if (a == "--fov") s.fov = float(std::atof(val()));
        else if (a == "--frames") max_frames = std::atoi(val());
        else if (a == "--checker") s.gingham = false;
        else if (a == "--no-shadows") s.shadows = false;
        else if (a == "--brute") s.brute = true;
        else if (a == "--show-traced") s.show_traced = true;
        else if (a == "--validate") validate = true;
        else if (a == "--no-vsync") vsync = false;
        else return usage();
    }
    if (mode == "--selftest") return selftest();
    s.depth = glm::clamp(s.depth, 0, 16);
    s.samples = glm::clamp(s.samples, 1, 4);
    s.edge_rays = glm::clamp(s.edge_rays, 1, 16);
    s.density = glm::clamp(s.density, .1f, 1.f);
    s.sharpness = glm::clamp(s.sharpness, 0.f, 1.f);
    s.fov = glm::clamp(s.fov, 20.f, 120.f);
    if (w < 16 || h < 16 || w * s.samples > 16384 || h * s.samples > 16384) return usage();
    scene::build();

    if (!shot.empty() || mode == "--bench") {
        if (!gpu::init(nullptr, w, h, validate, false)) return 1;
        int rc = 0;
        {
            Renderer r;
            std::vector<float> ms;
            auto line = [&](const char* label) {
                float t = 0;
                for (float m : ms) t += m;
                std::printf("%-34s %7.2f ms  (", label, t);
                for (size_t i = 0; i < ms.size(); i++) std::printf("%s%.2f", i ? " + " : "", ms[i]);
                std::printf(")");
            };
            if (!shot.empty()) {
                auto px = render_still(r, s, time, 6, &ms);
                for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
                if (!stbi_write_png(shot.c_str(), w, h, 4, px.data(), w * 4)) { std::fprintf(stderr, "Cannot write %s\n", shot.c_str()); rc = 1; }
                line(shot.c_str());
                std::puts("");
            } else {
                std::printf("%s, %dx%d, %d objects, median GPU time (passes: ids, [sparse rays, blend], trace, resolve)\n", gpu::device_name(), w, h, shared::object_count);
                std::vector<uint8_t> ref;
                auto run = [&](const char* label, Settings c, bool is_ref) {
                    auto px = render_still(r, c, time, 9, &ms);
                    line(label);
                    if (is_ref) { ref = px; std::puts("  reference"); return; }
                    double e = 0; size_t bad = 0;
                    for (size_t i = 0; i < px.size(); i += 4) {
                        int worst = 0;
                        for (size_t k = 0; k < 3; k++) { int d = std::abs(int(px[i + k]) - ref[i + k]); e += d * d; worst = std::max(worst, d); }
                        bad += worst > 16;
                    }
                    e /= double(px.size() / 4 * 3);
                    std::printf("  %5.1f dB, %.2f%% pixels visibly off\n", e > 0 ? 10 * std::log10(65025 / e) : 99., 100. * double(bad) / double(px.size() / 4));
                };
                Settings c = s;
                c.edge_rays = s.edge_rays = 1;
                c.density = 1;
                render_still(r, c, time, 60, nullptr); // let GPU clocks settle
                run("every pixel traced", c, true);
                c.brute = true; run("  same, no grid (brute force)", c, false); c.brute = false;
                for (float d : {.5f, .33f, .25f})
                    for (float sh : {.7f, .3f, 0.f}) {
                        c.density = d; c.sharpness = sh;
                        char b[64]; std::snprintf(b, sizeof b, "density %.2f, sharpness %.1f", d, sh);
                        run(b, c, false);
                    }
                c = s; c.density = 1;
                for (int d : {1, 2, 3, 8}) { c.depth = d; char b[64]; std::snprintf(b, sizeof b, "ray depth %d (reference is %d)", d, s.depth); run(b, c, false); }
                c = s; c.density = 1; c.shadows = false; run("no shadows", c, false);
            }
        }
        rc |= gpu::error_count() > 0;
        gpu::shutdown();
        return rc;
    }

    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_Window* win = SDL_CreateWindow("Shards of Scintillation", w, h, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) { std::fprintf(stderr, "Window: %s\n", SDL_GetError()); return 1; }
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    if (!gpu::init(win, w, h, validate, vsync)) return 1;
    {
        Renderer r;
        Governor gov;
        bool run = true, walking = true, ui = true, hold_fps = true;
        float fps = 60, yaw = 0, pitch = 0, look_yaw = 0;
        vec3 eye = scene::path(time);
        uint64_t last = SDL_GetTicksNS();
        for (int frame = 0; run && (!max_frames || frame < max_frames); frame++) {
            float mx = 0, my = 0;
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                gpu::ui_event(e);
                if (e.type == SDL_EVENT_QUIT) run = false;
                if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                    if (e.key.key == SDLK_ESCAPE) run = false;
                    if (e.key.key == SDLK_TAB) ui = !ui;
                    if (e.key.key == SDLK_SPACE) { walking = !walking; yaw += look_yaw; look_yaw = 0; }
                    if (e.key.key == SDLK_F11) SDL_SetWindowFullscreen(win, !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
                }
                if (e.type == SDL_EVENT_MOUSE_MOTION && (e.motion.state & SDL_BUTTON_LMASK) && !ImGui::GetIO().WantCaptureMouse) { mx += e.motion.xrel; my += e.motion.yrel; }
            }
            uint64_t now = SDL_GetTicksNS();
            float dt = glm::min(float(now - last) * 1e-9f, .1f);
            last = now;
            pitch = glm::clamp(pitch - my * .003f, -1.5f, 1.5f);
            if (walking) {
                time = std::fmod(time + dt, scene::LOOP_SECONDS);
                look_yaw += mx * .003f;
                scene::walk(time, yaw, eye);
            } else {
                yaw += mx * .003f;
                const bool* k = SDL_GetKeyboardState(nullptr);
                float v = dt * (k[SDL_SCANCODE_LSHIFT] ? 8.f : 2.5f);
                vec3 fw{std::cos(yaw), 0, std::sin(yaw)}, rt{-fw.z, 0, fw.x};
                eye += v * (fw * float(k[SDL_SCANCODE_W] - k[SDL_SCANCODE_S]) + rt * float(k[SDL_SCANCODE_D] - k[SDL_SCANCODE_A]) +
                            vec3(0, 1, 0) * float(k[SDL_SCANCODE_E] - k[SDL_SCANCODE_Q]));
                eye.y = glm::max(eye.y, .1f);
            }
            int fw, fh;
            if (!gpu::begin_frame(fw, fh)) { SDL_Delay(10); continue; }
            Settings used = s;
            if (hold_fps) { gov.update(total_ms(), .9f * 1000.f / fps, s.samples); gov.apply(used); }
            scene::aim(eye, yaw + look_yaw, pitch, glm::radians(s.fov), float(fw), float(fh));
            r.draw(used, fw, fh);
            gpu::ui_new_frame();
            if (ui) {
                ImGui::Begin("Shards", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
                ImGui::Text("%s  %dx%d", gpu::device_name(), fw, fh);
                ImGui::Text("GPU %.1f ms   %.0f fps", total_ms(), ImGui::GetIO().Framerate);
                ImGui::Text("in use: density %.2f, sharpness %.2f, edge rays %d, antialiasing %d", used.density, used.sharpness, used.edge_rays, used.samples);
                ImGui::SliderInt("Ray depth", &s.depth, 0, 16);
                ImGui::SliderInt("Antialiasing", &s.samples, 1, 4, "%d per side", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SliderFloat("Ray density", &s.density, .1f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SliderFloat("Sharpness", &s.sharpness, 0.f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SliderInt("Edge rays", &s.edge_rays, 1, 16, "%d", ImGuiSliderFlags_AlwaysClamp);
                ImGui::Checkbox("Hold frame rate", &hold_fps);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(90);
                ImGui::SliderFloat("fps", &fps, 20, 144, "%.0f", ImGuiSliderFlags_AlwaysClamp);
                ImGui::Checkbox("Gingham", &s.gingham); ImGui::SameLine();
                ImGui::Checkbox("Shadows", &s.shadows); ImGui::SameLine();
                ImGui::Checkbox("Show traced pixels", &s.show_traced);
                ImGui::SliderFloat("Field of view", &s.fov, 20, 120, "%.0f", ImGuiSliderFlags_AlwaysClamp);
                ImGui::TextUnformatted("Drag: look   Space: walk/free   WASD QE: move\nTab: panel   F11: full screen   Esc: quit");
                ImGui::End();
            }
            gpu::end_frame();
        }
        if (max_frames) std::printf("GPU %.2f ms, quality %.2f, antialiasing reduced by %d\n", total_ms(), gov.quality, gov.cut);
    }
    int rc = gpu::error_count() > 0;
    gpu::shutdown();
    ImGui::DestroyContext();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return rc;
}
