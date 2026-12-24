// PC side of the 680x0 forest: bakes the tables, previews frames, and dumps the tables big-endian for a 68k.
#include "../src/output.h"
extern "C" {
#include "forest.h"
}
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

static constexpr float FM = M, F1 = ONE;
static Tables T;
static float px[TREES], pz[TREES], pr[TREES], ph[TREES], pl[TREES];
static uint8_t pal[256][3], sky_lines[180][3]; // the sky's colour on each screen line: 100 for the 200-line modes, then 80 for 160 lines

static void walk(float a, float& x, float& z) { float r = 4.6f + 1.1f * std::sin(3 * a); x = r * std::cos(a); z = r * std::sin(a); }
static View view(float turn) { // 0..1 round the walk
    float a = turn * 6.2831853f, x, z, x2, z2;
    walk(a, x, z); walk(a + .25f, x2, z2);
    float l = std::hypot(x2 - x, z2 - z);
    return {s16(x * FM), s16(1.7f * FM), s16(z * FM), s16((x2 - x) / l * (F1 - 1)), s16((z2 - z) / l * (F1 - 1))};
}

static bool shaded(float x, float z) {
    const float sx = .55f / .75f, sz = .35f / .75f; // the sun moves this far sideways per metre up
    for (int i = 0; i < TREES; i++)
        for (float y = 0; y < ph[i]; y += .06f) {
            float r = y < pl[i] ? .16f * pr[i] : pr[i] * (ph[i] - y) / (ph[i] - pl[i]);
            if (std::hypot(x + sx * y - px[i], z + sz * y - pz[i]) < r) return true;
        }
    return false;
}

static void bake() {
    std::mt19937 rng(1987);
    auto rnd = [&](float a, float b) { return a + (b - a) * float(rng() >> 8) / 16777216.f; };
    for (int i = 0, tries = 0; i < TREES; tries++) {
        if (tries > 400000) { std::puts("no room for the trees"); std::exit(1); }
        float h = rnd(2.4f, 5.2f), r = h * rnd(.18f, .25f), a = rnd(0, 6.2831853f), d = 7.9f * std::sqrt(rnd(0, 1)), x = d * std::cos(a), z = d * std::sin(a);
        bool ok = true;
        for (int k = 0; k < 400 && ok; k++) { float wx, wz; walk(k * 6.2831853f / 400, wx, wz); ok = std::hypot(wx - x, wz - z) > r + .65f; }
        for (int k = 0; k < i && ok; k++) ok = std::hypot(px[k] - x, pz[k] - z) > pr[k] + r + .1f;
        if (!ok) continue;
        px[i] = x; pz[i] = z; pr[i] = r; ph[i] = h; pl[i] = rnd(.35f, .7f);
        float k = r / (h - pl[i]), n = std::sqrt(1 + k * k);
        T.tree[i] = {s16(x * FM), s16(z * FM), s16(r * FM) * ONE, s16(h * FM), s16(pl[i] * FM), s16(k * F1), s16(k * F1 / n), s16(F1 / n), s16(.16f * r * FM), s16(r * FM), s16(T_TREE + i % 2)};
        i++;
    }
    const float turn = 6.2831853f;
    for (int i = 0; i < ANG + ANG / 4; i++) T.sine[i] = s16(std::lround(std::sin(i * turn / float(ANG)) * (F1 - 1)));
    for (int i = 0; i <= 256; i++) T.acos_[i] = s16(std::lround(std::acos(i / 256.f) * float(ANG) / turn));
    for (int i = 0; i < RSQ; i++) T.rsq[i] = s16(std::min(32767.f, 2048 / std::sqrt((i + .5f) / 1024)));
    for (int i = 0; i < REC; i++) T.rec[i] = s16(std::min(32767.f, F1 / (1 + (i - 511.5f) / 1024)));
    for (int i = 0; i <= 64; i++) T.bulge[i] = u8(std::lround(127 * std::sqrt(1 - i * i / 4096.f)));
    for (int i = 0; i < SKY_STEPS; i++) { float m = (i + .5f) / 64; T.sky[i] = u8(std::min(15.f, 16 * std::pow(m / std::sqrt(1 + m * m), .55f))); }
    for (int z = 0; z < 64; z++)
        for (int x = 0; x < 64; x++) T.sector[z * 64 + x] = s16(2 * (NEAR + 1) * (int((std::atan2(z - 31.5f, x - 31.5f) / turn + 1) * float(SECTORS)) % SECTORS));
    const int tints[] = {T_GOLD, T_RED, T_BLUE};
    for (int i = 0; i < TREES; i++) { // a spiral of chrome balls, just touching the canopy
        float a = rnd(0, turn), k = pr[i] / (ph[i] - pl[i]), l = std::sqrt(1 + k * k);
        for (int j = 0; j < ORNAMENTS; j++, a += 2.4f) {
            float r = rnd(.08f, .12f), y = pl[i] + .25f + (ph[i] - pl[i] - 1.f) * (float(j) + .5f) / float(ORNAMENTS), d = k * (ph[i] - y) + r / l;
            T.ornament[i][j] = {s16((px[i] + d * std::cos(a)) * FM), s16((pz[i] + d * std::sin(a)) * FM), s16((y + r * k / l) * FM), s16(r * FM),
                                s16(std::cos(a) * (F1 - 1)), s16(std::sin(a) * (F1 - 1)), s16(tints[(i + j) % 3] << 5)};
        }
    }
    for (int i = 0; i < 256; i++) {
        float x = (float(i % 16) - 7.5f) / 8, y = (7.5f - float(i / 16)) / 8, z = std::sqrt(std::max(0.f, 1 - x * x - y * y));
        float right = 2 * z * x, up = 2 * z * y, ahead = 1 - 2 * z * z, level = std::max(std::hypot(right, ahead), 1e-3f);
        if (up >= 0) T.ball[i] = {0, 0, s16(T.sky[int(std::min(255.f, up / level * 64))])};
        else if (level > -up * 1.5f) T.ball[i] = {0, 0, HAZE};
        else T.ball[i] = {s16(right / -up * 4096), s16(ahead / -up * 4096), -1};
    }
    int longest = 0; double total = 0;
    for (int i = 0; i < TREES; i++)
        for (int s = 0; s < SECTORS; s++) {
            std::vector<std::pair<float, int>> found;
            for (int j = 0; j < TREES; j++) {
                if (j == i) continue;
                float dx = px[j] - px[i], dz = pz[j] - pz[i], d = std::hypot(dx, dz);
                float half = std::asin(std::min(1.f, (pr[i] + pr[j]) / d)) + turn / float(SECTORS) / 2 + .05f; // .05: the direction table's steps
                float off = std::remainder(std::atan2(dz, dx) - (s + .5f) * turn / float(SECTORS), turn);
                if (std::abs(off) < half) found.push_back({d - pr[j], j});
            }
            std::sort(found.begin(), found.end());
            longest = std::max(longest, int(found.size()));
            int n = std::min(int(found.size()), int(NEAR));
            total += n;
            for (int k = 0; k <= NEAR; k++) T.near_[i][s][k] = s16(k < n ? found[k].second * int(sizeof(Tree)) : -1);
        }
    std::printf("candidates per direction: %.1f on average, longest list %d (keeps %d); tables %zu bytes\n", total / double(TREES * SECTORS), longest, NEAR, sizeof T);
    for (int z = 0; z < 256; z++)
        for (int x = 0; x < 256; x++) {
            float wx = (float(x < 128 ? x : x - 256) + .5f) / 8, wz = (float(z < 128 ? z : z - 256) + .5f) / 8;
            T.floor[z * 256 + x] = u8(FLOOR0 + (x >> 3 & 1) + (z >> 3 & 1) + (shaded(wx, wz) ? 3 : 0));
        }
    float base[32][3] = {};
    for (int i = 0; i < 16; i++) { float k = std::pow((i + .5f) / 16, 1.f); for (int c = 0; c < 3; c++) { const float lo[] = {.78f, .87f, 1.f}, hi[] = {.08f, .22f, .68f}; base[i][c] = lo[c] + (hi[c] - lo[c]) * k; } }
    const float fl[3][3] = {{.93f, .92f, .88f}, {.825f, .475f, .46f}, {.72f, .03f, .04f}}, sun[3] = {1.01f, .98f, .98f}, dim[3] = {.30f, .34f, .42f};
    for (int i = 0; i < 3; i++) for (int c = 0; c < 3; c++) { base[FLOOR0 + i][c] = fl[i][c] * sun[c]; base[FLOOR0 + 3 + i][c] = fl[i][c] * dim[c]; base[HAZE][c] = .8f * fl[1][c] * sun[c]; }
    const float bark[3] = {.30f, .18f, .09f};
    for (int c = 0; c < 3; c++) { base[TRUNK][c] = bark[c]; base[TRUNK_DARK][c] = .7f * bark[c]; }
    const float g[2][3] = {{.14f, .52f, .24f}, {.10f, .60f, .20f}};
    const float metal[3][3] = {{1.f, .72f, .22f}, {.15f, .32f, .98f}, {.95f, .10f, .08f}};
    float tint[8][3];
    for (int i = 0; i < 8; i++) for (int c = 0; c < 3; c++) tint[i][c] = i == T_GOLD || i == T_BLUE || i == T_RED ? metal[i == T_GOLD ? 0 : i == T_BLUE ? 1 : 2][c] : i == 1 || i == 2 ? g[i - 1][c] : i == 5 || i == 6 ? g[i - 5][c] * .55f : 1;
    for (int i = 0; i < 256; i++) for (int c = 0; c < 3; c++) pal[i][c] = uint8_t(255 * std::pow(std::min(1.f, base[i & 31][c] * tint[i >> 5][c]), 1 / 2.2f) + .5f);
    for (int i = 0; i < 180; i++) { // the same gradient as base 0 to 15, without the steps
        int h = i < 100 ? 200 : 160;
        float m = (float(h / 2 - (i < 100 ? i : i - 100)) - .5f) / float(h * 887 >> 10), k = std::pow(m / std::sqrt(1 + m * m), .55f);
        const float lo[] = {.78f, .87f, 1.f}, hi[] = {.08f, .22f, .68f};
        for (int c = 0; c < 3; c++) sky_lines[i][c] = uint8_t(255 * std::pow(lo[c] + (hi[c] - lo[c]) * k, 1 / 2.2f) + .5f);
    }
}

// The same picture by brute force in floating point, to check the integer version against.
struct F3 { float x, y, z; };
static bool cone(int i, F3 o, F3 d, float& t, F3& n, bool& bark) {
    float k = pr[i] / (ph[i] - pl[i]), qx = o.x - px[i], qz = o.z - pz[i], yy = o.y - ph[i];
    bool hit = false;
    float A = d.x * d.x + d.z * d.z - k * k * d.y * d.y, B = qx * d.x + qz * d.z - k * k * yy * d.y, C = qx * qx + qz * qz - k * k * yy * yy, D = B * B - A * C;
    if (D > 0) for (float s : {-1.f, 1.f}) {
        float u = (-B + s * std::sqrt(D)) / A, y = o.y + u * d.y;
        if (u > 1e-3f && u < t && y >= pl[i] && y <= ph[i]) {
            float x = qx + u * d.x, z = qz + u * d.z, r = std::hypot(x, z), l = std::sqrt(1 + k * k);
            t = u; hit = true; bark = false; n = {x / r / l, k / l, z / r / l};
        }
    }
    float w = .16f * pr[i];
    A = d.x * d.x + d.z * d.z; B = qx * d.x + qz * d.z; D = B * B - A * (qx * qx + qz * qz - w * w);
    if (D > 0) { float u = (-B - std::sqrt(D)) / A, y = o.y + u * d.y; if (u > 1e-3f && u < t && y > 0 && y < pl[i]) { t = u; hit = true; bark = true; } }
    return hit;
}
static int exact(F3 o, F3 d, int self, int bounce) {
    float t = 1e9f; F3 n{}; bool bark = false; int who = -1;
    for (int i = 0; i < TREES; i++) if (i != self && cone(i, o, d, t, n, bark)) who = i;
    float h = std::hypot(d.x, d.z);
    if (who < 0 || (d.y < 0 && o.y / -d.y < t)) {
        if (d.y >= 0) return !bounce ? int(SKY0) : T.sky[std::min(255, int(d.y / h * 64))];
        float u = o.y / -d.y;
        if (bounce == 2 || u * (bounce ? h : 1) >= (bounce ? 8 : 15)) return HAZE;
        return T.floor[(int(std::floor((o.z + u * d.z) * 8)) & 255) * 256 + (int(std::floor((o.x + u * d.x) * 8)) & 255)];
    }
    if (bark) return bounce ? TRUNK_DARK : TRUNK;
    float dn = d.x * n.x + d.y * n.y + d.z * n.z;
    F3 p{o.x + t * d.x, o.y + t * d.y, o.z + t * d.z}, r{d.x - 2 * dn * n.x, d.y - 2 * dn * n.y, d.z - 2 * dn * n.z};
    if (bounce == 1) return (r.y < 0 ? int(HAZE) : T.sky[std::min(255, int(r.y / std::hypot(r.x, r.z) * 64))]) | 256; // a tree in a tree
    int c = exact(p, r, who, 1), tint = T.tree[who].tint;
    return c & 256 ? (c & 31) | (tint + T_TREE2 - T_TREE) << 5 : c | tint << 5;
}
static bool check(int w, int h, int all) {
    static u8 buf[MAX_W * MAX_H];
    long off = 0, total = 0;
    for (int k = 0; k < 40; k++) { // all round the walk
        View v = view(k / 40.f + .01f);
        render(&T, &v, buf, w, h, all);
        float f = float(h * 887 >> 10), fx = v.fx / F1, fz = v.fz / F1;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            float a = (x + .5f - w / 2) / f, b = (h / 2 - y - .5f) / f;
            int c = exact({v.x / FM, v.y / FM, v.z / FM}, {fx - a * fz, b, fz + a * fx}, -1, 0), g = buf[y * w + x], worst = 0, tint = g >> 5;
            if (tint == T_GOLD || tint == T_BLUE || tint == T_RED) continue; // ornaments are left out of the exact picture
            if (IS_SPARE(g)) { std::printf("colour %d is meant to be free\n", g); return false; }
            for (int q = 0; q < 3; q++) worst = std::max(worst, std::abs(pal[c][q] - pal[g][q]));
            off += worst > 24; total++;
        }
    }
    std::printf("%dx%d, %s: %.1f%% of pixels visibly differ from floating-point brute force\n", w, h, all ? "tracing every tree pixel" : "tracing where neighbours differ", 100. * off / total);
    return 100. * off / total < 5;
}

// Reads an IFF picture back and compares it with what the screen shows. The sky's shades may be a little off.
static bool check_ilbm(const std::string& path, int w, int h, int shift, int all) {
    static u8 buf[MAX_W * MAX_H];
    View v = view(.06f);
    render(&T, &v, buf, w, h, all);
    const int W = w << shift, H = h << shift, lines = h == 160 ? 80 : 100;
    const uint8_t* sky = sky_lines[h == 160 ? 100 : 0];
    std::vector<u8> file(ILBM_SIZE(W, H));
    bool ok = ilbm(file.data(), buf, w, h, shift, pal[0], sky, lines) == file.size() && !std::memcmp(&file[828], "BODY", 4);
    int sky_off = 0, off = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        int c = 0, was = buf[(y >> shift) * w + (x >> shift)];
        for (int k = 0; k < 8; k++) c |= (file[size_t(836 + (y * 8 + k) * (W / 8) + x / 8)] >> (7 - x % 8) & 1) << k;
        for (int q = 0; q < 3; q++) {
            int got = file[size_t(60 + 3 * c + q)];
            if (was == SKY0) sky_off = std::max(sky_off, std::abs(got - sky[3 * (y * lines / (H / 2)) + q]));
            else off += got != pal[was][q];
        }
    }
    std::printf("IFF %dx%d: sky within %d of 255, %d other differences\n", W, H, sky_off, off);
    FILE* f = std::fopen(path.c_str(), "wb");
    ok &= f && std::fwrite(file.data(), 1, file.size(), f) == file.size() && std::fclose(f) == 0;
    return ok && sky_off <= 4 && !off;
}

static Image frame(float turn, int w, int h, int zoom, int all) {
    static u8 buf[MAX_W * MAX_H];
    View v = view(turn);
    render(&T, &v, buf, w, h, all);
    Image im{w * zoom, h * zoom, std::vector<uint8_t>(size_t(w) * h * zoom * zoom * 4)};
    for (int y = 0; y < im.h; y++)
        for (int x = 0; x < im.w; x++) {
            uint8_t *o = &im.rgba[(size_t(y) * im.w + x) * 4], c = buf[y / zoom * w + x / zoom];
            int lines = h == 160 ? 160 : 200, line = y * lines / im.h;
            std::memcpy(o, c == SKY0 ? sky_lines[h == 160 ? line + 100 : line] : pal[c], 3); o[3] = 255;
        }
    return im;
}

static_assert(offsetof(Tables, sector) == 480 && offsetof(Tables, rsq) == 8672 && offsetof(Tables, rec) == 13280 && offsetof(Tables, sky) == 18402 &&
              offsetof(Tables, bulge) == 18658, "forest.s holds these offsets");
static_assert(offsetof(Column, dd) == 4 && sizeof(Bin) == 16 && offsetof(Bin, kb) == 8);

int main(int argc, char** argv) { // forest OUTDIR
    if (argc != 2) { std::puts("forest OUTPUT-FOLDER"); return 2; }
    std::string out = std::string(argv[1]) + "/";
    bake();
    bool ok = check(160, 100, 1) & check(320, 200, 1) & check(160, 100, 0) & check(256, 160, 0) & check(320, 200, 0);
    ok &= check(640, 400, 1) & check_ilbm(out + "lo.iff", 160, 100, 1, 0) & check_ilbm(out + "mid.iff", 256, 160, 0, 0) & check_ilbm(out + "hi.iff", 320, 200, 0, 0) & check_ilbm(out + "still.iff", 640, 400, 0, 1);
#ifdef COUNT_WORK
    tree_px = tests = hits = setups = 0;
#endif
    for (int i = 0; i < 4; i++) {
        ok &= write_image(out + "lo" + std::to_string(i) + ".png", frame(i / 4.f + .06f, 160, 100, 4, 0), 90);
        ok &= write_image(out + "hi" + std::to_string(i) + ".png", frame(i / 4.f + .06f, 320, 200, 2, 0), 90);
        ok &= write_image(out + "co" + std::to_string(i) + ".png", frame(i / 4.f + .06f, 320, 200, 2, 1), 90);
    }
#ifdef COUNT_WORK
    std::printf("320x200 + 160x100, mean of 4 views: %ld tree pixels, %.2f tests each, %.0f%% hit a tree, %.2f exact rays\n", tree_px / 4, double(tests) / tree_px, 100. * hits / tree_px, double(setups) / tree_px);
#endif
    // s16 fields swapped, bytes as they are; then 256 views round the walk, the palette, and the sky's lines
    std::vector<uint8_t> raw(reinterpret_cast<uint8_t*>(&T), reinterpret_cast<uint8_t*>(&T + 1));
    auto swap = [&](size_t from, size_t to) { for (size_t i = from; i < to; i += 2) std::swap(raw[i], raw[i + 1]); };
    swap(0, offsetof(Tables, sky)); swap(offsetof(Tables, near_), offsetof(Tables, floor));
    for (int i = 0; i < TREES; i++) { uint8_t* r = &raw[i * sizeof(Tree) + offsetof(Tree, r14)]; std::swap(r[0], r[2]); std::swap(r[1], r[3]); }
    for (int i = 0; i < 256; i++) { View v = view(i / 256.f + .06f); size_t at = raw.size(); raw.resize(at + sizeof v); std::memcpy(&raw[at], &v, sizeof v); swap(at, raw.size()); }
    raw.insert(raw.end(), &pal[0][0], &pal[0][0] + sizeof pal);
    raw.insert(raw.end(), &sky_lines[0][0], &sky_lines[0][0] + sizeof sky_lines);
    FILE* f = std::fopen((out + "tables.bin").c_str(), "wb");
    ok &= f && std::fwrite(raw.data(), 1, raw.size(), f) == raw.size() && std::fclose(f) == 0;
    return ok ? 0 : 1;
}
