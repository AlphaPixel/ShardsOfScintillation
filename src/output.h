// Rendered images, the CPU renderer, and file output. No GPU or window code.
#pragma once
#include "scene.h"

#include <cstdint>
#include <string>
#include <vector>

struct Image { int w = 0, h = 0; std::vector<uint8_t> rgba; };

Image cpu_render(const Settings& s, int w, int h); // call scene::pose first
int cpu_threads();

bool write_image(const std::string& path, const Image& image, float quality); // .png or .webp

class WebpVideo {
public:
    WebpVideo(int w, int h, float quality);
    ~WebpVideo();
    WebpVideo(const WebpVideo&) = delete;
    WebpVideo& operator=(const WebpVideo&) = delete;
    bool add(const Image& frame, int at_ms);
    bool save(const std::string& path, int end_ms);
private:
    struct State;
    State* s;
};
