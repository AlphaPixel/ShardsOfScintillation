#version 450
#extension GL_GOOGLE_include_directive : require
#define USE_GRID
#include "scene.glsl"
#include "surface.glsl"
layout(location = 0) out vec4 o;
void main() { // one texel per sparse sample, traced through the centre of a real pixel
    ivec2 px = sparse_pixel(ivec2(gl_FragCoord.xy));
    vec3 d = pixel_ray(vec2(px) + .5);
    o = vec4(traced(first_hit(surface_at(px), d), F.eye.xyz, d, F.q2.y), 1);
}
