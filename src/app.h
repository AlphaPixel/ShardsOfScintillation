// GPU entry points for main.cpp. Not built when SHARDS_GPU is "none".
#pragma once
#include "output.h"

void gpu_choose(const std::string& name); // part of the GPU's name; call first
bool gpu_open(int w, int h, bool validate); // offscreen
Image gpu_render(const Settings& s, float seconds, std::vector<float>* pass_ms = nullptr); // pass_ms: also time each pass
void gpu_bench(Settings s, int w, int h, float seconds);
int gpu_close(); // non-zero if validation found errors
int gpu_window(Settings s, int w, int h, float seconds, bool validate, bool vsync, int max_frames);
