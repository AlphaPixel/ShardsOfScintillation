// Work shared by the passes that shade first surfaces.
// A surface code is SKY, FLOOR, or object * 8 + part + 2.
layout(binding = 3) uniform usampler2D id_tex;

int surface_at(ivec2 px) { // sky and floor are never drawn into the id buffer
    int s = int(texelFetch(id_tex, px, 0).r);
    return s != 0 ? s : (pixel_ray(vec2(px) + .5).y < 0. ? FLOOR : SKY);
}

Hit first_hit(int s, vec3 d) {
    Hit h; h.t = FAR; h.id = SKY; h.part = P_BODY;
    if (s == FLOOR) { h.t = -F.eye.y / d.y; h.id = FLOOR; }
    else if (s > FLOOR) isect_shape((s - 2) / 8, F.eye.xyz, d, h);
    return h;
}

// The pixel a sparse ray is traced through.
ivec2 sparse_pixel(ivec2 c) { return min(ivec2((vec2(c) + .5) / F.res.z), ivec2(F.res.xy) - 1); }

vec4 shaded(Hit h, vec3 d, vec3 s, vec3 debug) {
    vec3 c = finish(h, d, s);
    return vec4(F.q2.z > .5 && h.id != SKY ? mix(c, debug, .55) : c, 1);
}
