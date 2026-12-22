#version 450
#extension GL_GOOGLE_include_directive : require
#define USE_GRID
#include "scene.glsl"
#include "surface.glsl"
layout(early_fragment_tests) in; // skips pixels blend.frag already finished
layout(location = 0) out vec4 o;

void main() {
    vec3 d = pixel_ray(gl_FragCoord.xy);
    int id = surface_at(ivec2(gl_FragCoord.xy));
    Hit h = first_hit(id, d);
    vec3 s = vec3(0);
    int n = max(int(F.eye.w), 1), got = 0;
    for (int k = 0; k <= n; k++) {
        if (k == n && got > 0) break; // the extra round is a centre ray, if every other one missed
        // spread the rays over the pixel; a single ray goes through the centre
        vec3 e = k == n ? d : pixel_ray(gl_FragCoord.xy + ray_offset(k, n));
        Hit g = first_hit(id, e);
        // this ray slipped past the outline or onto another part: outlines are the antialiasing setting's job
        if (k < n && (g.id != h.id || g.part != h.part || g.t <= 0.)) continue;
        s += min(traced(g, F.eye.xyz, e, F.q2.y), vec3(1.5));
        got++;
    }
    s /= float(got);
    o = shaded(h, d, s, vec3(1, .1, .1));
}
