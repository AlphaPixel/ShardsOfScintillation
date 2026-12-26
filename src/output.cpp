#include "output.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push, 0)
#define STBI_MSC_SECURE_CRT
#endif
#include <stb_image_write.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <webp/encode.h>
#include <webp/mux.h>

#include <cstdio>

static bool write_file(const std::string& path, const uint8_t* data, size_t n) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(data, 1, n, f) == n;
    return std::fclose(f) == 0 && ok;
}

bool write_image(const std::string& path, const Image& im, float quality) {
    if (path.size() > 5 && path.substr(path.size() - 5) == ".webp") {
        uint8_t* data = nullptr;
        size_t n = WebPEncodeRGBA(im.rgba.data(), im.w, im.h, im.w * 4, quality, &data);
        bool ok = n && write_file(path, data, n);
        WebPFree(data);
        return ok;
    }
    return stbi_write_png(path.c_str(), im.w, im.h, 4, im.rgba.data(), im.w * 4) != 0;
}

struct WebpVideo::State { WebPAnimEncoder* enc = nullptr; WebPConfig config; int w, h; };

WebpVideo::WebpVideo(int w, int h, float quality) : s(new State) {
    s->w = w; s->h = h;
    WebPAnimEncoderOptions o;
    if (!WebPAnimEncoderOptionsInit(&o) || !WebPConfigPreset(&s->config, WEBP_PRESET_PICTURE, quality)) return;
    o.kmin = 0; o.kmax = 1; // whole frames: otherwise blocks that barely change go stale and show as patches
    s->config.method = 2; // fast: every pixel changes each frame, so harder searching gains little
    s->config.thread_level = 1;
    s->enc = WebPAnimEncoderNew(w, h, &o);
}

WebpVideo::~WebpVideo() {
    if (s->enc) WebPAnimEncoderDelete(s->enc);
    delete s;
}

bool WebpVideo::add(const Image& f, int at_ms) {
    WebPPicture p;
    if (!s->enc || f.w != s->w || f.h != s->h || !WebPPictureInit(&p)) return false;
    p.width = f.w; p.height = f.h;
    p.use_argb = 1;
    bool ok = WebPPictureImportRGBX(&p, f.rgba.data(), f.w * 4) && WebPAnimEncoderAdd(s->enc, &p, at_ms, &s->config);
    WebPPictureFree(&p);
    return ok;
}

bool WebpVideo::save(const std::string& path, int end_ms) {
    WebPData data;
    WebPDataInit(&data);
    bool ok = s->enc && WebPAnimEncoderAdd(s->enc, nullptr, end_ms, nullptr) && WebPAnimEncoderAssemble(s->enc, &data) &&
              write_file(path, data.bytes, data.size);
    if (!ok && s->enc) std::fprintf(stderr, "WebP: %s\n", WebPAnimEncoderGetError(s->enc));
    WebPDataClear(&data);
    return ok;
}
