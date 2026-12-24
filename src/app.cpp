// Everything that uses the GPU: the renderer, its benchmark and the interactive window.
#include "app.h"

#include "gpu.h"

#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <imgui.h>

#include <chrono>
#include <cstdio>
#include <future>
#include <memory>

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
    void draw(const Settings& s, int out_w, int out_h, gpu::Tex to = gpu::SCREEN) {
        const float scale = s.samples > 1 ? 1.f : s.scale;
        int nw = scale < 1 ? int(std::ceil(float(out_w) * scale)) : out_w * s.samples, nh = scale < 1 ? int(std::ceil(float(out_h) * scale)) : out_h * s.samples;
        if (nw != w || nh != h) {
            for (gpu::Tex t : {id, depth, ray, img}) gpu::release(t);
            w = nw; h = nh;
            id = gpu::texture(w, h, gpu::Fmt::R16UI);
            depth = gpu::texture(w, h, gpu::Fmt::D32);
            ray = gpu::texture(w, h, gpu::Fmt::RGBA16F);
            img = gpu::texture(w, h, gpu::Fmt::RGBA16F);
        }
        scene::configure(s, w / s.samples, h / s.samples);
        F.rt.w = scale < 1 ? float(w) / float(out_w) : 1.f;
        F.up.w = scale < 1 ? float(h) / float(out_h) : 1.f;
        gpu::Slice u0 = gpu::uniform(shared::OBJ, sizeof shared::OBJ), u1 = gpu::uniform(&F, sizeof F);
        gpu::pass({id, depth, w, h, gbuf, {u0, u1}, {}, 5 * 8 * 6, shared::object_count});
        const bool sparse = s.density < 1.f || (s.edge_rays > 1 && s.sharpness > 0.f);
        if (sparse) {
            gpu::pass({ray, 0, int(std::ceil(float(w) * s.density)), int(std::ceil(float(h) * s.density)), rays, {u0, u1}, {grid, id}});
            gpu::pass({img, depth, w, h, blend, {u0, u1}, {gpu::NO_TEX, id, ray}});
        }
        gpu::pass({img, depth, w, h, shade, {u0, u1}, {grid, id}, 3, 1, sparse});
        gpu::pass({to, 0, out_w, out_h, resolve, {u0, u1}, {img}});
    }
};

// Holds a GPU time budget by lowering edge rays and ray depth, then ray density, then sharpness. If that is not enough it
// takes a step down: less antialiasing, and once that is gone a smaller drawn size, which comes before lower density.
// Steps are visible, so going back up waits for lasting room, and twice as long after each step down.
struct Governor {
    static constexpr int SIZES = 2; // drawn size steps, of 1/6
    float quality = 1.f;
    int cut = 0, low = 0, high = 0, wait = 120, steps = 0;
    void update(float ms, float budget, int samples) {
        if (ms <= 0) return;
        const float floor = .08f;
        const int most = samples - 1 + SIZES;
        quality = glm::clamp(quality * glm::clamp(std::pow(budget / ms, .3f), .9f, 1.04f), floor, 1.f);
        cut = glm::min(cut, most);
        const bool sizing = cut >= samples - 1 && cut < most;
        low = sizing ? (quality < .6f ? low + 1 : 0) : (quality <= floor && ms > budget ? low + 1 : 0);
        high = quality >= 1.f ? high + 1 : 0;
        if (low > 20 && cut < most) { cut++; steps++; low = 0; quality = sizing ? .75f : .5f; wait = glm::min(wait * 2, 7200); }
        if (high > wait && cut > 0) { cut--; steps++; high = 0; quality = cut >= samples - 1 ? .7f : .25f; }
    }
    void apply(Settings& s) const {
        const int fewer = glm::min(cut, s.samples - 1);
        s.samples -= fewer;
        s.scale = glm::min(s.scale, 1.f - float(cut - fewer) / 6.f);
        s.depth = glm::min(s.depth, quality < .35f ? 1 : quality < .9f ? 2 : s.depth);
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

// `frames` > 1 also measures: the median time of each pass, after a short warm-up.
static Image render_still(Renderer& r, const Settings& s, float t, int frames, std::vector<float>* ms) {
    Image out;
    std::vector<std::vector<float>> all;
    for (int i = 0; i < (ms ? frames + 2 : frames); i++) {
        int w, h;
        if (!gpu::begin_frame(w, h)) continue;
        if (i >= 3) all.push_back(gpu::pass_ms()); // skip warm-up; results lag two frames
        scene::pose(s, t, w, h);
        out.w = w; out.h = h;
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
    out.rgba = gpu::read(gpu::SCREEN);
    return out;
}

static std::unique_ptr<Renderer> offscreen;

void gpu_choose(const std::string& name) { gpu::wanted = name; }

bool gpu_open(int w, int h, bool validate) {
    if (!gpu::init(nullptr, w, h, validate, false)) return false;
    offscreen = std::make_unique<Renderer>();
    return true;
}

Image gpu_render(const Settings& s, float seconds, std::vector<float>* pass_ms) {
    return render_still(*offscreen, s, seconds, pass_ms ? 6 : 1, pass_ms);
}

int gpu_close() {
    offscreen.reset();
    int rc = gpu::error_count() > 0;
    gpu::shutdown();
    return rc;
}

void gpu_bench(Settings s, int w, int h, float time) {
    Renderer& r = *offscreen;
    std::vector<float> ms;
    auto line = [&](const char* label) {
        float t = 0;
        for (float m : ms) t += m;
        std::printf("%-34s %7.2f ms  (", label, t);
        for (size_t i = 0; i < ms.size(); i++) std::printf("%s%.2f", i ? " + " : "", ms[i]);
        std::printf(")");
    };
    std::printf("%s, %dx%d, %d objects, median GPU time (passes: ids, [sparse rays, blend], trace, resolve)\n", gpu::device_name(), w, h, shared::object_count);
    Image ref;
    auto run = [&](const char* label, Settings c, bool is_ref) {
        auto px = render_still(r, c, time, 9, &ms);
        line(label);
        if (is_ref) { ref = px; std::puts("  reference"); return; }
        double e = 0; size_t bad = 0;
        for (size_t i = 0; i < px.rgba.size(); i += 4) {
            int worst = 0;
            for (size_t k = 0; k < 3; k++) { int d = std::abs(int(px.rgba[i + k]) - ref.rgba[i + k]); e += d * d; worst = std::max(worst, d); }
            bad += worst > 16;
        }
        e /= double(px.rgba.size() / 4 * 3);
        std::printf("  %5.1f dB, %.2f%% pixels visibly off\n", e > 0 ? 10 * std::log10(65025 / e) : 99., 100. * double(bad) / double(px.rgba.size() / 4));
    };
    Settings c = s;
    c.edge_rays = s.edge_rays = 1;
    c.density = 1;
    render_still(r, c, time, 60, nullptr); // let GPU clocks settle
    run("every pixel traced", c, true);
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

// The settings for a still that nobody waits a sixtieth of a second for.
static Settings best(Settings s, int w, int h) {
    s.depth = glm::max(s.depth, 8);
    s.edge_rays = glm::max(s.edge_rays, 4);
    s.sharpness = s.scale = s.density = 1;
    s.show_traced = false;
    // Known limit: 75 million samples take about 1.7 GB, and 4 per side stop fitting above 2.1K. Draw it in tiles to go further
    for (s.samples = 4; s.samples > 1 && double(w) * h * s.samples * s.samples > 75e6;) s.samples--;
    return s;
}

// Writes PNGs to the Pictures folder, compressing them in the background.
struct Screenshots {
    std::future<bool> job;
    std::string path, note; // UTF-8
    void save(Image im) {
        if (job.valid()) job.wait();
        const char* dir = SDL_GetUserFolder(SDL_FOLDER_PICTURES); // ends in a separator
        int n = 1;
        do path = (dir ? dir : "") + ("shards-" + std::to_string(n++) + ".png"); while (SDL_GetPathInfo(path.c_str(), nullptr));
        note = "Saving " + path;
        job = std::async(std::launch::async, [im = std::move(im), to = path]() mutable {
            SDL_Surface* s = SDL_CreateSurfaceFrom(im.w, im.h, SDL_PIXELFORMAT_RGBA32, im.rgba.data(), im.w * 4);
            bool ok = s && SDL_SavePNG(s, to.c_str());
            SDL_DestroySurface(s);
            return ok;
        });
    }
    void update(bool wait = false) {
        if (!job.valid() || (!wait && job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) return;
        note = (job.get() ? "Saved " : "Could not save ") + path;
        std::puts(note.c_str());
        std::fflush(stdout);
    }
};

int gpu_window(Settings s, int w, int h, float time, bool validate, bool vsync, int max_frames) {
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
        Screenshots shots;
        bool run = true, walking = true, ui = true, hold_fps = true;
        float fps = 60, yaw = 0, pitch = 0, look_yaw = 0;
        vec3 eye = scene::path(time);
        float clock = time; // the Juggler keeps going when the walk stops
        uint64_t last = SDL_GetTicksNS();
        for (int frame = 0; run && (!max_frames || frame < max_frames); frame++) {
            float mx = 0, my = 0;
            bool shoot = false, finest = false;
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                gpu::ui_event(e);
                if (e.type == SDL_EVENT_QUIT) run = false;
                if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                    if (e.key.key == SDLK_ESCAPE) run = false;
                    if (e.key.key == SDLK_TAB) ui = !ui;
                    if (e.key.key == SDLK_P) { shoot = true; finest = e.key.mod & SDL_KMOD_SHIFT; }
                    if (e.key.key == SDLK_SPACE) { walking = !walking; yaw += look_yaw; look_yaw = 0; }
                    if (e.key.key == SDLK_F11) SDL_SetWindowFullscreen(win, !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
                }
                if (e.type == SDL_EVENT_MOUSE_MOTION && (e.motion.state & SDL_BUTTON_LMASK) && !ImGui::GetIO().WantCaptureMouse) { mx += e.motion.xrel; my += e.motion.yrel; }
            }
            uint64_t now = SDL_GetTicksNS();
            float dt = glm::min(float(now - last) * 1e-9f, .1f);
            last = now;
            clock += dt;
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
            scene::animate(clock);
            gpu::Tex shot = 0;
            if (shoot) { // the picture alone, without the panel
                shot = gpu::texture(fw, fh, gpu::Fmt::Screen);
                r.draw(finest ? best(s, fw, fh) : used, fw, fh, shot);
            }
            r.draw(used, fw, fh);
            shots.update();
            gpu::ui_new_frame();
            if (ui) {
                ImGui::Begin("Shards", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
                ImGui::Text("%s  %dx%d", gpu::device_name(), fw, fh);
                ImGui::Text("GPU %.1f ms   %.0f fps", total_ms(), ImGui::GetIO().Framerate);
                ImGui::Text("in use: depth %d, size %.2f, density %.2f, sharpness %.2f, edge rays %d, antialiasing %d", used.depth, used.scale, used.density, used.sharpness, used.edge_rays, used.samples);
                ImGui::SliderInt("Ray depth", &s.depth, 0, 16);
                ImGui::SliderInt("Antialiasing", &s.samples, 1, 4, "%d per side", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SliderFloat("Drawn size", &s.scale, .5f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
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
                ImGui::TextUnformatted("Drag: look   Space: walk/free   WASD QE: move\nTab: panel   F11: full screen   Esc: quit\nP: save a picture   Shift+P: save it in full quality");
                if (!shots.note.empty()) ImGui::TextUnformatted(shots.note.c_str());
                ImGui::End();
            }
            gpu::end_frame();
            if (shot) { shots.save({fw, fh, gpu::read(shot)}); gpu::release(shot); }
        }
        shots.update(true);
        if (max_frames) {
            Settings used = s;
            gov.apply(used);
            std::printf("GPU %.2f ms, quality %.2f: depth %d, edge rays %d, density %.2f, size %.2f, antialiasing %d, after %d steps\n", total_ms(), gov.quality,
                        used.depth, used.edge_rays, used.density, used.scale, used.samples, gov.steps);
        }
    }
    int rc = gpu::error_count() > 0;
    gpu::shutdown();
    ImGui::DestroyContext();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return rc;
}
