#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene.glsl"
// A coarse hull just outside each object: 5 bands of 8 sides. The fragment shader finds the exact surface.
const int SIDES = 8;
layout(location = 0) flat out int obj;
void main() {
    obj = gl_InstanceIndex;
    Obj ob = OBJ[obj];
    int v = gl_VertexIndex % 6, side = (gl_VertexIndex / 6) % SIDES, band = gl_VertexIndex / (6 * SIDES);
    int iu = (v == 1 || v == 2 || v == 4) ? 1 : 0, iv = (v == 2 || v == 4 || v == 5) ? 1 : 0;
    vec2 prof[6]; // radius, height
    float r = ob.a.w;
    int kind = shape(obj);
    if (kind >= GROUP) { gl_Position = vec4(0, 0, 0, 1); return; } // only their parts are visible
    if (kind == SPHERE) {
        float k = .4143 * r;
        prof = vec2[6](vec2(0, -r), vec2(k, -r), vec2(r, -k), vec2(r, k), vec2(k, r), vec2(0, r));
    } else if (kind == BOX) {
        prof = vec2[6](vec2(0, -ob.p), vec2(r, -ob.p), vec2(r, ob.p), vec2(0, ob.p), vec2(0, ob.p), vec2(0, ob.p));
    } else if (kind == OCTA) {
        prof = vec2[6](vec2(0, -ob.p), vec2(r, 0), vec2(0, ob.p), vec2(0, ob.p), vec2(0, ob.p), vec2(0, ob.p));
    } else {
        float t = r * TRUNK, y = ob.s;
        prof = vec2[6](vec2(0), vec2(t, 0), vec2(t, y), vec2(r, y), vec2(0, ob.q), vec2(0, ob.q));
    }
    vec2 q = prof[band + iv] * vec2(1.0824 * 1.002, 1.001); // 1/cos(pi/8), so flat sides clear the curve
    float a = 6.2831853 * float((side + iu) % SIDES) / SIDES;
    vec3 w = ob.a.xyz + vec3(q.x * cos(a), q.y, q.x * sin(a)) - F.eye.xyz;
    // infinite reversed-z
    gl_Position = vec4(dot(w, F.rt.xyz) / dot(F.rt.xyz, F.rt.xyz), -dot(w, F.up.xyz) / dot(F.up.xyz, F.up.xyz), F.fw.w, dot(w, F.fw.xyz));
}
