#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene.glsl"
layout(binding = 2) uniform sampler2D img;
layout(location = 0) out vec4 o;

// Cubic weights for the 4 texels round a point; .75 instead of the usual .5 sharpens a little.
vec4 cubic(float x) {
    const float a = -.75;
    vec4 d = vec4(1. + x, x, 1. - x, 2. - x);
    vec2 near = ((a + 2.) * d.yz - (a + 3.)) * d.yz * d.yz + 1.;
    vec2 far = a * (((d.xw - 5.) * d.xw + 8.) * d.xw - 4.);
    return vec4(far.x, near, far.y);
}

void upscale() {
    vec2 g = gl_FragCoord.xy * vec2(F.rt.w, F.up.w) - .5;
    ivec2 b = ivec2(floor(g)), last = ivec2(F.res.xy) - 1;
    vec4 wx = cubic(g.x - float(b.x)), wy = cubic(g.y - float(b.y));
    vec3 c = vec3(0), lo = vec3(1), hi = vec3(0);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        vec3 v = sqrt(clamp(texelFetch(img, clamp(b + ivec2(x, y) - 1, ivec2(0), last), 0).rgb, 0., 1.));
        c += v * wx[x] * wy[y];
        if (x % 3 != 0 && y % 3 != 0) { lo = min(lo, v); hi = max(hi, v); }
    }
    c = clamp(c, lo, hi);
    o = vec4(display(c * c), 1); // stay between the nearest four, so that edges get no halos
}

void main() { // box filter, clamping first so bright highlights keep smooth edges
    if (F.rt.w < 1.) { upscale(); return; }
    int n = int(F.res.w);
    ivec2 b = ivec2(gl_FragCoord.xy) * n;
    vec3 c = vec3(0);
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) c += clamp(texelFetch(img, b + ivec2(x, y), 0).rgb, 0., 1.);
    o = vec4(display(c / float(n * n)), 1);
}
