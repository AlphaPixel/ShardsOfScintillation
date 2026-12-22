#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene.glsl"
#include "surface.glsl"
layout(binding = 4) uniform sampler2D ray_tex;
layout(location = 0) out vec4 o;

// Fills pixels from the sparse rays that started on the same surface: a blend of the nearest four, or
// with several edge rays, the pixel's own ray if it has one. Where neighbours disagree a blend would blur an edge, so the
// pixel is discarded; it then stays open in the depth mask for shade.frag.
void main() {
    vec3 d = pixel_ray(gl_FragCoord.xy);
    ivec2 px = ivec2(gl_FragCoord.xy);
    int id = surface_at(px);
    if (id == SKY) { o = vec4(sky(d), 1); return; }
    vec2 g = gl_FragCoord.xy * F.res.z;
    ivec2 cell = ivec2(floor(g)), last = ivec2(ceil(F.res.xy * F.res.z)) - 1;
    // with one ray per retraced pixel, looking for the pixel's own ray costs more than it saves
    bool own = F.eye.w > 1.5 && sparse_pixel(cell) == px;
    vec3 mine = own ? texelFetch(ray_tex, cell, 0).rgb : vec3(0);
    float sharp = F.q.y;
    ivec2 b = ivec2(floor(g - .5));
    vec2 f = g - .5 - vec2(b);
    vec3 s = vec3(0), lo = own ? min(mine, vec3(1.5)) : vec3(1e9), hi = own ? lo : vec3(-1e9);
    float sum = 0.;
    int same = 0;
    for (int k = 0; k < 4; k++) {
        // own ray: look at the cells on each side; no ray: the 2x2 cells around the pixel
        ivec2 u = own ? ivec2(k == 0 ? -1 : k == 1 ? 1 : 0, k == 2 ? -1 : k == 3 ? 1 : 0) : ivec2(k & 1, k >> 1);
        ivec2 c = clamp((own ? cell : b) + u, ivec2(0), last);
        if (surface_at(sparse_pixel(c)) != id) continue;
        vec3 v = min(texelFetch(ray_tex, c, 0).rgb, vec3(1.5));
        float w = (u.x == 1 ? f.x : 1. - f.x) * (u.y == 1 ? f.y : 1. - f.y) + 1e-3;
        s += v * w; sum += w; same++;
        lo = min(lo, v); hi = max(hi, v);
    }
    vec3 e = (hi - lo) / (hi + lo + .1);
    bool differ = max(e.x, max(e.y, e.z)) > (1. - sharp) * .6;
    if (own ? sharp > 0. && differ : same == 0 || (sharp > 0. && (same < 4 || differ))) discard;
    o = finish(first_hit(id, d), d, own ? mine : s / sum, vec3(.1, .3, 1));
}
