// Work shared by the passes that shade first surfaces.
// A surface code is SKY, FLOOR, or object * 4 + part + 2.
layout(binding = 3) uniform usampler2D id_tex;

int surface_at(ivec2 px) { // sky and floor are never drawn into the id buffer
    int s = int(texelFetch(id_tex, px, 0).r);
    return s != 0 ? s : (pixel_ray(vec2(px) + .5).y < 0. ? FLOOR : SKY);
}

Hit first_hit(int s, vec3 d) {
    Hit h; h.t = FAR; h.id = SKY; h.part = P_BODY;
    if (s == FLOOR) { h.t = -F.eye.y / d.y; h.id = FLOOR; }
    else if (s > FLOOR) isect((s - 2) / 4, F.eye.xyz, d, h);
    return h;
}

// The pixel a sparse ray is traced through.
ivec2 sparse_pixel(ivec2 c) { return min(ivec2((vec2(c) + .5) / F.res.z), ivec2(F.res.xy) - 1); }

#ifdef USE_GRID
// Everything that needs extra rays: reflected/refracted colour, or sunlight (in .x) on diffuse surfaces.
vec3 traced(Hit h, vec3 d) {
    if (h.id == SKY) return vec3(0);
    if (material(h) != DIFFUSE) return radiance(h, F.eye.xyz, d, 0., F.q2.y);
    vec3 p = F.eye.xyz + d * h.t;
    return vec3(sunlight(p, normal_at(h, p)));
}
#endif

// Final colour from a traced or blended value. Floor pattern and trunks are always full resolution.
vec4 finish(Hit h, vec3 d, vec3 s, vec3 debug) {
    vec3 c = s;
    if (h.id == SKY) return vec4(sky(d), 1);
    if (material(h) == DIFFUSE) {
        vec3 p = F.eye.xyz + d * h.t;
        c = lit(albedo(h, p, d, F.q2.y * h.t), normal_at(h, p), s.x);
    }
    return vec4(F.q2.z > .5 ? mix(c, debug, .55) : c, 1);
}
