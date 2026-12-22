#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene.glsl"
layout(location = 0) flat in int obj;
layout(location = 0) out uint id;
out float gl_FragDepth;
void main() {
    vec3 d = pixel_ray(gl_FragCoord.xy);
    Hit h; h.t = FAR; h.id = SKY; h.part = P_BODY;
    isect_shape(obj, F.eye.xyz, d, h);
    if (h.id == SKY) discard;
    id = uint(obj * 8 + h.part + 2); // decoded in surface.glsl
    gl_FragDepth = F.fw.w / (h.t * dot(d, F.fw.xyz));
}
