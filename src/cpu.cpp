// The CPU renderer: the same geometry and shading code as the shaders, on every core.
#include "output.h"

#include <atomic>
#include <thread>

using namespace shared;

int cpu_threads() { return std::max(1, int(std::thread::hardware_concurrency())); }

template <class Fn> static void each_row(int rows, Fn&& fn) {
    std::atomic<int> next = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < cpu_threads(); t++)
        pool.emplace_back([&] { for (int y; (y = next++) < rows;) fn(y); });
    for (auto& t : pool) t.join();
}

Image cpu_render(const Settings& s, int w, int h) {
    scene::configure(s, w, h);
    const int W = w * s.samples, H = h * s.samples;
    struct Pixel { vec3 traced; int surface; float t; int part; };
    std::vector<Pixel> px(size_t(W) * H);
    std::vector<vec3> colour(px.size());

    // One ray through every pixel centre
    each_row(H, [&](int y) {
        float veil = 1;
        for (int x = 0; x < W; x++) {
            vec3 d = pixel_ray(vec2(x, y) + .5f);
            Hit h1 = closest(vec3(F.eye), d, 0, veil);
            px[size_t(y) * W + x] = {traced(h1, vec3(F.eye), d, F.q2.y), h1.id, h1.t, h1.part};
        }
    });
    // Several more where neighbours on the same surface disagree
    each_row(H, [&](int y) {
        float veil = 1;
        for (int x = 0; x < W; x++) {
            const Pixel& p = px[size_t(y) * W + x];
            vec3 d = pixel_ray(vec2(x, y) + .5f), v = p.traced;
            Hit h1{p.t, p.surface, p.part};
            if (s.edge_rays > 1 && s.sharpness > 0 && p.surface != SKY) {
                vec3 lo = min(v, vec3(1.5f)), hi = lo;
                for (int k = 0; k < 4; k++) {
                    int nx = x + (k == 0 ? -1 : k == 1), ny = y + (k == 2 ? -1 : k == 3);
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    const Pixel& q = px[size_t(ny) * W + nx];
                    if (q.surface != p.surface || q.part != p.part) continue;
                    lo = min(lo, min(q.traced, vec3(1.5f)));
                    hi = max(hi, min(q.traced, vec3(1.5f)));
                }
                if (differs(lo, hi)) {
                    vec3 sum(0);
                    int got = 0;
                    for (int k = 0; k < s.edge_rays; k++) {
                        vec3 e = pixel_ray(vec2(x, y) + .5f + ray_offset(k, s.edge_rays));
                        Hit g = closest(vec3(F.eye), e, 0, veil);
                        if (g.id != p.surface || g.part != p.part) continue;
                        sum += min(traced(g, vec3(F.eye), e, F.q2.y), vec3(1.5f));
                        got++;
                    }
                    if (got) v = sum / float(got);
                }
            }
            colour[size_t(y) * W + x] = finish(h1, d, v);
        }
    });

    Image out{w, h, std::vector<uint8_t>(size_t(w) * h * 4)};
    const int n = s.samples;
    each_row(h, [&](int y) {
        for (int x = 0; x < w; x++) {
            vec3 c(0);
            for (int j = 0; j < n; j++)
                for (int i = 0; i < n; i++) c += clamp(colour[size_t(y * n + j) * W + x * n + i], 0.f, 1.f);
            c = display(c / float(n * n)) * 255.f + .5f;
            uint8_t* o = &out.rgba[(size_t(y) * w + x) * 4];
            for (int k = 0; k < 3; k++) o[k] = uint8_t(c[k]);
            o[3] = 255;
        }
    });
    return out;
}
