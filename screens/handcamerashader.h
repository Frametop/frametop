// The camera hands' shaders (HANDS_VIEW_MODEL=camera): what ft-handview's GPU part draws them with
// (handview.cpp, Gpu::DrawCamera and the rim pass). handcamera.h has the cameras' side: the ring,
// which cameras see a hand, and the transforms these take as uniforms.
#pragma once

namespace handcamera {

// The camera hands (handcamera.h): the tracked hand's mesh (handmesh.h), `grow` metres fatter, each
// fragment coloured from the camera frame the hand was seen in. The body pass writes the colour
// as it is and the opacity in alpha as 0.5 + 0.5 * opacity, so the rim pass still finds the hand
// (alpha 0.5 and up) for the outline's antialiasing (kCameraRimFs).
inline const char *kCameraVs = R"(
attribute vec3 pos;
attribute vec3 nrm;
attribute float back;
uniform mat4 mvp;
uniform float grow;
varying vec3 wp;
varying vec3 wn;
varying float vback;
void main() {
    vec3 p = pos + nrm * grow;
    wp = p;
    wn = nrm;
    vback = back;
    gl_Position = mvp * vec4(p, 1.0);
})";
// Each fragment: the surface point (room) into each camera's image through its fisheye
// (Kannala-Brandt) model; the first of the two cameras that sees it colours it. The key: pixels
// about as bright as the IR-lit palm show. At the hand's edge a camera pixel mixes the hand with
// the darker room behind, so a half-keyed one would show as a dark rim round the hand: the key
// falls off faster (squared), and a part-transparent pixel takes the palm's brightness rather
// than its own (the edge fades out instead of darkening).
//
// What's cut away is discarded, not drawn clear: a clear fragment still wins the depth test, and
// hid the hand behind it (a finger's grown surface in front of the palm, the wrist's faded end in
// front of a hand held out along the arm). The far side of a piece is discarded too: it only shows
// where the near side was cut away, and would put the picture's hand there a second time. And a
// camera only colours what falls in the rows of its texture that are this frame's (`rows`): the
// rest of the texture is whatever an older frame left there.
inline const char *kCameraFs = R"(
precision highp float;
varying vec3 wp;
varying vec3 wn;
varying float vback;
uniform vec3 eye;
uniform sampler2D camA;
uniform sampler2D camB;
uniform mat4 toA;      // room -> camera A's frame (+z out of the lens)
uniform mat4 toB;
uniform vec4 fA;       // fx fy cx cy
uniform vec4 fB;
uniform vec4 kA;       // k1..k4
uniform vec4 kB;
uniform vec4 sA;       // width, height, usable radius (px), 1 if there's a frame
uniform vec4 sB;
uniform vec4 rows;     // the rows that are this frame's: A's first and one past its last, B's
uniform vec4 look;     // gain A, gain B, edge, key on (1/0)
uniform vec4 keyp;     // key lo, key hi, palm brightness A, B (0..1)
uniform vec3 tint;
uniform vec2 fade;     // the wrist's end: fading from fade.x to fade.y behind the wrist (m)
vec3 proj(mat4 M, vec4 f, vec4 k, vec4 s, vec2 rw, vec3 p) {
    vec3 c = (M * vec4(p, 1.0)).xyz;
    float r = length(c.xy);
    float th = atan(r, c.z);
    float t2 = th * th;
    float td = th * (1.0 + t2 * (k.x + t2 * (k.y + t2 * (k.z + t2 * k.w))));
    float sc = r > 1e-7 ? td / r : 0.0;
    vec2 px = vec2(f.x * c.x * sc + f.z, f.y * c.y * sc + f.w);
    float ok = (s.w > 0.5 && c.z > 0.01 && length(px - f.zw) < s.z &&
                px.x > 1.0 && px.y > 1.0 && px.x < s.x - 2.0 && px.y < s.y - 2.0 &&
                px.y >= rw.x && px.y <= rw.y - 1.0) ? 1.0 : 0.0;
    return vec3((px + 0.5) / s.xy, ok);
}
void main() {
    vec3 v = normalize(eye - wp);
    float facing = dot(normalize(wn), v);
    if (facing < 0.0 || vback > fade.y) discard;
    float l = 0.0, ref = 1.0, g = 1.0;
    vec3 a = proj(toA, fA, kA, sA, rows.xy, wp);
    if (a.z > 0.5) {
        l = texture2D(camA, a.xy).r;
        ref = keyp.z;
        g = look.x;
    } else {
        vec3 b = proj(toB, fB, kB, sB, rows.zw, wp);
        if (b.z < 0.5) discard;
        l = texture2D(camB, b.xy).r;
        ref = keyp.w;
        g = look.y;
    }
    float alpha = smoothstep(0.0, look.z, facing) * (1.0 - smoothstep(fade.x, fade.y, vback));
    float keyA = 1.0;
    if (look.w > 0.5) {
        keyA = smoothstep(keyp.x, keyp.y, l / max(ref, 0.02));
        keyA *= keyA;
        alpha *= keyA;
    }
    if (alpha < 0.03) discard;
    float le = mix(max(l, ref * 0.9), l, keyA);
    gl_FragColor = vec4(clamp(le * g, 0.0, 1.0) * tint, 0.5 + 0.5 * clamp(alpha, 0.0, 1.0));
})";

// The camera hands' second pass: the body's colour as it is, its opacity, and the outline's
// antialiasing (how much of the pixel's neighbourhood is hand), as kRimFs does it.
inline const char *kCameraRimFs = R"(
precision highp float;
uniform sampler2D tex;
uniform vec4 box;
uniform vec2 texel;
varying vec2 uv;
float hand(vec2 d) { return step(0.25, texture2D(tex, clamp(uv + d * texel, box.xy, box.zw)).a); }
void main() {
    vec4 c = texture2D(tex, uv);
    if (c.a < 0.25) discard;
    float cov = 2.0;
    for (int i = 0; i < 8; ++i) {
        float a = float(i) * 0.7853982;
        cov += hand(vec2(cos(a), sin(a)) * 0.7);
    }
    gl_FragColor = vec4(c.rgb, (cov / 10.0) * clamp(c.a * 2.0 - 1.0, 0.0, 1.0));
})";

}  // namespace handcamera
