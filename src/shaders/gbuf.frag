#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene.glsl"
layout(location = 0) flat in int obj;
layout(location = 0) out uint id;
layout(depth_less) out float gl_FragDepth; // the surface is behind the hull, so early rejection stays valid
void main() {
    vec3 d = pixel_ray(gl_FragCoord.xy);
    Hit h; h.t = FAR; h.id = SKY; h.part = P_BODY;
    isect(obj, F.eye.xyz, d, h);
    if (h.id == SKY) discard;
    id = uint(obj * 4 + h.part + 2); // decoded in surface.glsl
    gl_FragDepth = min(F.fw.w / (h.t * dot(d, F.fw.xyz)), gl_FragCoord.z);
}
