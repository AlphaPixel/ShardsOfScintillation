#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene.glsl"
layout(binding = 2) uniform sampler2D img;
layout(location = 0) out vec4 o;
void main() { // box filter, clamping first so bright highlights keep smooth edges
    int n = int(F.res.w);
    ivec2 b = ivec2(gl_FragCoord.xy) * n;
    vec3 c = vec3(0);
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) c += clamp(texelFetch(img, b + ivec2(x, y), 0).rgb, 0., 1.);
    o = vec4(pow(c / float(n * n), vec3(1. / 2.2)), 1);
}
