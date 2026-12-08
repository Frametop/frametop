// The glove looks (HANDS_VIEW_STYLE galaxy, cosmos, nebula, blackhole, celestial, milkyway,
// rainbow, neon, chrome, xray, anime, ninja): ft-handview's model drawn as a glove, coloured in the
// body pass by kGloveFs from where each point is on the hand, instead of by the rim pass's fresnel.
// They move: clouds drift, stars twinkle, lights run up the fingers. A fist charges the palm (a
// galaxy's core, a black hole's disc, a sun). Only the hand models are drawn this way; the robot
// and the capsules keep handstyle's ghost look under a glove look.
//
// The body pass writes the glove's colour into the scratch buffer (rgb) and its opacity in alpha,
// as 0.5 + 0.5 * opacity, so the rim pass still finds the hand (alpha 0.5 and up) for its outline's
// antialiasing (kGloveRimFs). The far side and the model's inside aren't drawn over the near side
// (depth), as in the other looks; the wrist end isn't capped: a glove's cuff is open.
//
// The shading works in the hand's own frame (Frame: the wrist, along it toward the middle knuckle,
// across it toward the index finger, and out of the back of the hand), so the patterns stay on the
// hand as it moves. No GPU calls here: the frame and the charge are plain math (tests/handview_test.cpp).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>

namespace handgloves {

// The looks, in kGloveFs's order (its `glove` uniform; handstyle::Style::glove).
inline constexpr const char *kNames[] = {"galaxy", "cosmos", "nebula", "blackhole", "celestial", "milkyway",
                                         "rainbow", "neon", "chrome", "xray", "anime", "ninja"};
constexpr int kCount = int(sizeof kNames / sizeof kNames[0]);

inline int Find(const char *name) {
    for (int i = 0; i < kCount; ++i)
        if (!std::strcmp(kNames[i], name)) return i;
    return -1;
}

// The hand's frame in the room: from the wrist, `along` toward the middle knuckle, `across` toward
// the index finger (square to along), `back` out of the back of the hand.
struct Frame {
    float wrist[3], along[3], across[3], back[3];
    bool ok = false;
};

namespace detail {
inline void Sub(const float a[3], const float b[3], float o[3]) { o[0] = a[0] - b[0], o[1] = a[1] - b[1], o[2] = a[2] - b[2]; }
inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline void Cross(const float a[3], const float b[3], float o[3]) {
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}
inline bool Unit(float v[3]) {
    const float n = std::sqrt(Dot(v, v));
    if (!(n > 1e-6f)) return false;
    for (int i = 0; i < 3; ++i) v[i] /= n;
    return true;
}
}  // namespace detail

// `p`: the hand's 21 points, MediaPipe's order (the wrist, then each finger's four, thumb first).
inline Frame FrameOf(const float p[21][3], bool right) {
    using namespace detail;
    Frame f;
    std::memcpy(f.wrist, p[0], sizeof f.wrist);
    Sub(p[9], p[0], f.along);
    Sub(p[5], p[17], f.across);   // the little finger's knuckle to the index finger's
    if (!Unit(f.along)) return f;
    const float d = Dot(f.across, f.along);
    for (int i = 0; i < 3; ++i) f.across[i] -= d * f.along[i];
    if (!Unit(f.across)) return f;
    // a right hand, palm down and pointing away: along ahead, across to the left (its thumb's
    // side), the back up = along x across; a left hand's across is to the right, so the other way
    if (right) Cross(f.along, f.across, f.back);
    else Cross(f.across, f.along, f.back);
    f.ok = Unit(f.back);
    return f;
}

// How far into a fist, 0 (open) to 1: the fingertips' mean distance from the wrist against the
// palm's length (wrist to middle knuckle), about 1.9 open and 1.0 in a fist.
inline float Charge(const float p[21][3]) {
    float palm[3];
    detail::Sub(p[9], p[0], palm);
    const float len = std::sqrt(detail::Dot(palm, palm));
    if (!(len > 1e-4f)) return 0;
    float sum = 0;
    for (int tip : {8, 12, 16, 20}) {
        float d[3];
        detail::Sub(p[tip], p[0], d);
        sum += std::sqrt(detail::Dot(d, d));
    }
    const float r = sum / 4 / len;
    const float k = std::clamp((1.45f - r) / (1.45f - 1.1f), 0.0f, 1.0f);
    return k * k * (3 - 2 * k);
}

// The body pass for a glove: kSkinVs's surface, coloured. Out: rgb the colour, a 0.5 + 0.5 * its
// opacity (the fade toward the forearm included).
inline const char *kGloveFs = R"(
precision highp float;
uniform vec3 eye;
uniform vec2 fade;
uniform vec3 hwrist;     // the hand's frame (handgloves::Frame)
uniform vec3 halong;
uniform vec3 hacross;
uniform vec3 hback;
uniform vec3 tips[5];    // the fingertips, thumb first (kSkinVs's)
uniform float time;      // seconds, wrapped
uniform float glove;     // which look (handgloves::kNames)
uniform float charge;    // a fist, 0..1
varying vec3 vn;
varying vec3 vv;
varying float vback;
varying float vtip;

float hash(vec3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(vec3 x) {
    vec3 i = floor(x), f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1, 0, 0)), f.x), mix(hash(i + vec3(0, 1, 0)), hash(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash(i + vec3(0, 0, 1)), hash(i + vec3(1, 0, 1)), f.x), mix(hash(i + vec3(0, 1, 1)), hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
float fbm(vec3 p) { return 0.5 * noise(p) + 0.25 * noise(p * 2.03) + 0.125 * noise(p * 4.01); }
vec3 hue(float h) { return clamp(abs(fract(h + vec3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0, 0.0, 1.0); }
float nearTip(vec3 wp, float r) {
    float d = min(min(distance(wp, tips[0]), distance(wp, tips[1])),
                  min(distance(wp, tips[2]), min(distance(wp, tips[3]), distance(wp, tips[4]))));
    return 1.0 - smoothstep(r * 0.3, r, d);
}
vec3 chrome(vec3 v, vec3 n, float dark) {
    vec3 r = reflect(-v, n);
    float env = 0.5 + 0.5 * r.y;
    vec3 c = mix(vec3(0.02 * dark), vec3(0.55, 0.56, 0.62) * dark, pow(env, 2.0));
    return c + vec3(1.0) * pow(max(dot(r, normalize(vec3(0.2, 0.9, 0.3))), 0.0), 80.0);
}
// a spiral of two arms round the palm's middle, r metres out at most
float arms(vec2 pc, float tight, float spin, float r) {
    float d = length(pc), ang = atan(pc.y, pc.x);
    return pow(0.5 + 0.5 * cos(2.0 * ang - log(d + 0.002) * tight + time * spin), 5.0) * (1.0 - smoothstep(0.0, r, d));
}

void main() {
    if (vback > fade.y) discard;
    vec3 wp = eye - vv;
    vec3 v = normalize(vv), n = normalize(vn);
    if (dot(n, v) < 0.0) n = -n;
    float facing = clamp(dot(n, v), 0.0, 1.0);
    float rim = pow(1.0 - facing, 2.0);
    vec3 rel = wp - hwrist;
    vec3 local = vec3(dot(rel, hacross), dot(rel, halong), dot(rel, hback));   // across, along, out of the back
    vec2 pc = local.xy - vec2(0.0, 0.05);   // from the palm's middle
    float palm = step(local.z, 0.004);      // on the palm's side
    float onBack = smoothstep(0.0, 0.35, dot(n, hback));
    vec3 col;
    float a = 1.0;
    if (glove < 0.5) {
        // galaxy: midnight purple, a swirling nebula, twinkling stars fixed in the glove, a violet
        // rim; a bright core in the palm in a fist
        vec3 sp = local * 38.0;
        float swirl = fbm(sp * 0.6 + vec3(0.0, 0.0, time * 0.12) + fbm(sp * 0.3 - time * 0.05) * 2.0);
        vec3 neb = mix(vec3(0.04, 0.0, 0.12), vec3(0.6, 0.15, 0.95), smoothstep(0.3, 0.75, swirl));
        neb += vec3(0.1, 0.45, 1.0) * smoothstep(0.5, 0.85, fbm(sp * 1.3 + time * 0.08)) * 0.9;
        neb += vec3(1.0, 0.3, 0.7) * smoothstep(0.7, 0.95, fbm(sp * 0.8 - time * 0.06)) * 0.5;
        vec3 cell = floor(local * 300.0);
        float star = step(0.972, hash(cell)) * (0.45 + 0.55 * sin(time * (2.0 + 6.0 * hash(cell + 7.0)) + hash(cell) * 40.0));
        float shift = 0.5 + 0.5 * sin(dot(n, hback) * 4.0 + time * 0.5);   // turning the wrist shifts the colours
        col = neb * (0.5 + 0.6 * shift) + vec3(1.0, 0.95, 0.9) * star * 1.6 + vec3(0.45, 0.3, 1.0) * rim * 0.9;
        col += vec3(0.8, 0.7, 1.0) * (1.0 - smoothstep(0.0, 0.035, length(pc))) * palm * charge * 2.0;
    } else if (glove < 1.5) {
        // cosmos: many-coloured nebulas, twinkling stars, supernovas flashing over the glove
        vec3 sp = local * 30.0;
        float w1 = fbm(sp * 0.7 + vec3(time * 0.1, 0.0, 0.0) + fbm(sp * 0.4 + time * 0.03) * 2.5);
        float w2 = fbm(sp * 1.1 - vec3(0.0, time * 0.07, 0.0));
        vec3 neb = vec3(0.01, 0.0, 0.03);
        neb += vec3(0.9, 0.2, 0.5) * smoothstep(0.45, 0.85, w1) * 0.8;
        neb += vec3(0.1, 0.7, 0.8) * smoothstep(0.55, 0.9, w2) * 0.7;
        neb += vec3(1.0, 0.55, 0.1) * smoothstep(0.75, 0.95, w1 * w2 * 1.6) * 0.8;
        vec3 cell = floor(local * 320.0);
        float star = step(0.965, hash(cell)) * (0.4 + 0.6 * sin(time * (2.0 + 7.0 * hash(cell + 3.0)) + hash(cell) * 50.0));
        col = neb + vec3(1.0) * star * 1.8 + vec3(0.6, 0.4, 1.0) * rim * 0.8;
        for (int i = 0; i < 3; ++i) {   // supernovas: an expanding ring and a flash, somewhere new each time
            float t = time * 0.35 + float(i) * 0.37;
            float k = floor(t), f = fract(t);
            vec2 c = vec2(hash(vec3(k, float(i), 1.0)) - 0.5, hash(vec3(k, float(i), 2.0))) * vec2(0.08, 0.17);
            float d = length(local.xy - c);
            float ring = (1.0 - smoothstep(0.0, 0.004, abs(d - f * 0.05))) * (1.0 - f);
            float flash = (1.0 - smoothstep(0.0, 0.012 * (1.0 - f), d)) * (1.0 - f);
            col += mix(vec3(1.0, 0.7, 0.3), vec3(0.5, 0.8, 1.0), hash(vec3(k, float(i), 4.0))) * (ring * 1.5 + flash * 2.5);
        }
    } else if (glove < 2.5) {
        // nebula: purple, blue and pink clouds flowing through the glove, stars, a galaxy turning in
        // the palm round a core that brightens in a fist
        vec3 sp = local * 34.0;
        float flow = fbm(sp * 0.6 + vec3(0.0, -time * 0.25, time * 0.05) + fbm(sp * 0.35 + time * 0.04) * 2.2);
        float flow2 = fbm(sp * 1.2 + vec3(time * 0.08, 0.0, 0.0));
        vec3 neb = vec3(0.005, 0.0, 0.02);
        neb += vec3(0.35, 0.08, 0.75) * smoothstep(0.35, 0.8, flow);
        neb += vec3(0.95, 0.25, 0.7) * smoothstep(0.62, 0.92, flow * flow2 * 1.7) * 0.9;
        neb += vec3(0.15, 0.4, 1.0) * smoothstep(0.55, 0.9, flow2) * 0.6;
        vec3 cell = floor(local * 340.0);
        float star = step(0.97, hash(cell)) * (0.35 + 0.65 * sin(time * (1.5 + 6.0 * hash(cell + 5.0)) + hash(cell) * 30.0));
        float core = 1.0 - smoothstep(0.0, 0.012 + 0.01 * charge, length(pc));
        col = neb + vec3(1.0, 0.95, 1.0) * star * 1.7 + vec3(0.55, 0.3, 1.0) * rim
            + (vec3(0.8, 0.5, 1.0) * arms(pc, 6.0, 1.6, 0.04) * 1.4 + vec3(1.0, 0.85, 1.0) * core * (0.8 + 2.5 * charge)) * palm;
    } else if (glove < 3.5) {
        // black hole: black and violet armour, stars bent round the palm, dark energy flowing up the
        // fingers, an event horizon with a turning disc in the palm (bigger in a fist)
        vec3 r = reflect(-v, n);
        vec3 armour = mix(vec3(0.004, 0.0, 0.01), vec3(0.12, 0.04, 0.2), pow(0.5 + 0.5 * r.y, 2.5));
        armour += vec3(0.6, 0.4, 1.0) * pow(max(dot(r, normalize(vec3(0.2, 0.9, 0.3))), 0.0), 60.0);
        float pr = length(pc), pa = atan(pc.y, pc.x);
        float bend = pa + 0.02 / (pr + 0.01) + time * 0.4;
        vec3 sc = floor(vec3(cos(bend) * pr * 400.0, sin(bend) * pr * 400.0, local.z * 200.0));
        float lensed = step(0.975, hash(sc)) * (0.3 + rim);
        float flowv = pow(0.5 + 0.5 * sin(local.y * 140.0 - time * 6.0 + local.x * 40.0), 10.0) * step(0.07, local.y);
        float darkE = flowv * (0.5 + 0.5 * noise(wp * 120.0 + time));
        float horizon = 1.0 - smoothstep(0.008 + 0.004 * charge, 0.011 + 0.004 * charge, pr);
        float disc = 1.0 - smoothstep(0.0, 0.004 + 0.003 * charge, abs(pr - 0.016 - 0.005 * charge));
        float dop = 0.6 + 0.4 * sin(pa + time * 3.0);
        float swirl = pow(0.5 + 0.5 * sin(pa * 3.0 + 0.3 / (pr + 0.01) - time * 5.0), 4.0) * (1.0 - smoothstep(0.012, 0.035, pr));
        vec3 discCol = mix(vec3(0.6, 0.3, 1.0), vec3(1.0, 0.8, 0.5), dop);
        col = armour + vec3(0.45, 0.15, 0.9) * rim * 1.3 + vec3(0.8, 0.7, 1.0) * lensed * 1.5 + vec3(0.5, 0.1, 0.9) * darkE * 1.2;
        col += palm * (discCol * disc * (1.2 + 1.5 * charge) * dop + vec3(0.4, 0.2, 0.9) * swirl * 0.8);
        col = mix(col, vec3(0.0), palm * horizon);
    } else if (glove < 4.5) {
        // celestial: white and gold armour, deep blue inlays with constellations on the back,
        // golden runes drifting, glowing fingertips, a sun in the palm in a fist
        vec3 r = reflect(-v, n);
        float env = 0.5 + 0.5 * r.y;
        vec3 gold = mix(vec3(0.35, 0.22, 0.05), vec3(1.0, 0.85, 0.45), pow(env, 1.5));
        vec3 white = mix(vec3(0.55, 0.58, 0.66), vec3(1.0), pow(env, 1.2));
        float bands = smoothstep(0.42, 0.5, abs(fract(local.y * 28.0) - 0.5));
        vec3 base = mix(white, gold, bands) + vec3(1.0, 0.95, 0.8) * pow(max(dot(r, normalize(vec3(0.2, 0.9, 0.3))), 0.0), 50.0);
        float topv = smoothstep(0.2, 0.6, dot(n, hback));
        vec3 inlay = vec3(0.02, 0.06, 0.25) + vec3(0.1, 0.3, 0.9) * fbm(local * 50.0 + time * 0.1) * 0.6;
        vec2 gq = vec2(local.x * 110.0, local.y * 70.0);
        vec2 gc = floor(gq), gf = fract(gq);
        float st = step(0.55, hash(vec3(gc, 11.0)));
        vec2 sp2 = vec2(0.3) + 0.4 * vec2(hash(vec3(gc, 1.0)), hash(vec3(gc, 2.0)));
        float dot1 = (1.0 - smoothstep(0.0, 0.12, length(gf - sp2))) * st;
        float lineY = (1.0 - smoothstep(0.0, 0.05, abs(gf.x - sp2.x))) * st * step(0.6, hash(vec3(gc, 4.0)));
        float twinkle = 0.6 + 0.4 * sin(time * 3.0 + hash(vec3(gc, 7.0)) * 20.0);
        col = mix(base, inlay + vec3(0.8, 0.9, 1.0) * (dot1 * 2.0 * twinkle + lineY * 0.5), topv * 0.85);
        vec2 rq = vec2(local.x * 90.0, local.y * 70.0 + time * 0.8);
        vec2 rc = floor(rq), rf = fract(rq);
        float h = hash(vec3(rc, 5.0));
        float stroke = h > 0.55 ? step(abs(rf.x - 0.5), 0.08) : h > 0.35 ? step(abs(rf.y - 0.5), 0.08) : step(abs(rf.x - rf.y), 0.1);
        float runes = stroke * step(0.5, hash(vec3(rc, 9.0))) * topv * step(0.01, local.y) * step(local.y, 0.085);
        col += vec3(1.0, 0.85, 0.4) * runes * 1.4 + vec3(0.5, 0.7, 1.0) * nearTip(wp, 0.016) * 1.5 + vec3(0.4, 0.6, 1.0) * rim * 0.6;
        col += vec3(1.0, 0.95, 0.8) * (1.0 - smoothstep(0.0, 0.02, length(pc))) * palm * charge * 2.0;
    } else if (glove < 5.5) {
        // milky way: a night-sky glove, the galaxy's bright band across the back of the hand with
        // dark dust lanes through it, dense stars in it, a spiral galaxy turning in the palm
        vec3 sp = local * 30.0;
        float acr = local.x * 0.9 - (local.y - 0.06) * 0.4 + 0.004 * sin(local.y * 45.0 + time * 0.3);
        float band = exp(-(acr * acr) / (0.02 * 0.02));
        float glow = fbm(sp * 0.8 + vec3(0.0, time * 0.05, 0.0));
        float dust = smoothstep(0.48, 0.72, fbm(sp * 1.7 + vec3(time * 0.02, 0.0, 3.0))) * band;
        vec3 sky = vec3(0.004, 0.008, 0.03) + vec3(0.02, 0.035, 0.11) * glow;
        vec3 milky = mix(vec3(0.5, 0.58, 0.95), vec3(1.0, 0.86, 0.62), glow) * band * (0.55 + 0.9 * glow);
        vec3 cell = floor(local * 420.0);
        float star = step(0.982 - 0.06 * band, hash(cell)) * (0.5 + 0.5 * sin(time * (1.0 + 5.0 * hash(cell + 2.0)) + hash(cell) * 40.0));
        vec3 starCol = mix(vec3(0.7, 0.8, 1.0), vec3(1.0, 0.86, 0.7), hash(cell + 9.0));
        col = sky + milky * (1.0 - 0.85 * dust) + starCol * star * 1.9 + vec3(0.5, 0.6, 1.0) * rim * 0.7;
        float core = 1.0 - smoothstep(0.0, 0.01 + 0.012 * charge, length(pc));
        col += palm * (vec3(0.9, 0.85, 1.0) * arms(pc, 7.0, 1.2, 0.035) * 1.1 + vec3(1.0, 0.9, 0.7) * core * (0.7 + 2.5 * charge));
    } else if (glove < 6.5) {
        // rainbow: the hues flowing toward the fingertips
        col = hue(fract(local.y * 4.0 - time * 0.35)) * (0.45 + 0.55 * facing) + vec3(rim * 0.7);
        a = 0.93;
    } else if (glove < 7.5) {
        // neon: only the outline glows, cyan to pink running along the hand
        col = mix(vec3(0.1, 0.95, 1.0), vec3(1.0, 0.2, 0.9), 0.5 + 0.5 * sin(local.y * 30.0 - time * 3.0));
        a = smoothstep(0.05, 0.55, rim);
    } else if (glove < 8.5) {
        // chrome: a mirror hand, red light on one side and blue on the other, gaps at the knuckles
        col = chrome(v, n, 1.0);
        vec3 rightV = normalize(cross(vec3(0.0, 1.0, 0.0), v));
        col += mix(vec3(1.0, 0.08, 0.22), vec3(0.15, 0.4, 1.0), 0.5 + 0.5 * dot(n, rightV)) * (rim * 1.7 + 0.15);
        float seg = fract(local.y * 45.0);
        col *= 1.0 - 0.85 * (1.0 - smoothstep(0.0, 0.07, seg)) * step(0.085, local.y);
    } else if (glove < 9.5) {
        // x-ray: a see-through blue shell, its edges and a grid glowing, a scan line running up
        // the hand, flickering now and then
        float flicker = 0.85 + 0.15 * step(0.92, hash(vec3(floor(time * 24.0))));
        float grid = max(smoothstep(0.84, 0.95, abs(fract(local.y * 90.0) - 0.5) * 2.0),
                         smoothstep(0.84, 0.95, abs(fract(local.x * 90.0) - 0.5) * 2.0));
        float scan = 1.0 - smoothstep(0.0, 0.006, abs(local.y - (fract(time * 0.45) * 0.26 - 0.04)));
        col = vec3(0.1, 0.75, 1.0) * (0.35 + 1.4 * rim + 0.45 * grid + 1.2 * scan);
        a = clamp((0.12 + 0.8 * rim + 0.35 * grid + scan) * flicker, 0.0, 1.0);
    } else if (glove < 10.5) {
        // anime: a cel-shaded glove with a bold outline, an energy aura round its edges, glowing
        // fingertips, power gathering in the palm in a fist
        float ld = dot(n, normalize(vec3(0.3, 0.9, 0.4)));
        float cel = ld > 0.45 ? 1.0 : ld > -0.1 ? 0.7 : 0.45;
        vec3 base = vec3(0.12, 0.14, 0.32) * cel;
        float outline = smoothstep(0.55, 0.75, rim);
        vec3 energy = mix(vec3(0.25, 0.55, 1.0), vec3(0.85, 0.35, 1.0), 0.5 + 0.5 * sin(time * 1.5 + local.y * 20.0));
        float aura = smoothstep(0.15, 0.9, rim) * (0.6 + 0.4 * noise(wp * 90.0 + time * 3.0)) * 0.8;
        float core = (1.0 - smoothstep(0.0, 0.04, length(pc))) * step(local.z, 0.005);
        col = mix(base, vec3(0.02, 0.02, 0.05), outline * 0.85) + energy * (aura * 1.4 + nearTip(wp, 0.02) * 2.0 + core * charge * 2.5);
    } else {
        // ninja: matte black wraps, glowing runes on the back of the hand shifting violet to red, a
        // dark violet aura round the edges that flares in a fist
        float wrap = step(0.08, local.y) * smoothstep(0.35, 0.5, abs(fract(local.y * 70.0 + local.x * 25.0) - 0.5));
        vec3 cloth = vec3(0.03, 0.03, 0.035) * (0.8 + 0.5 * pow(facing, 3.0)) - wrap * 0.012;
        vec3 rune = mix(vec3(0.6, 0.1, 1.0), vec3(1.0, 0.1, 0.2), 0.5 + 0.5 * sin(time * 0.7));
        vec2 rc = floor(local.xy * vec2(120.0, 90.0));
        float glyph = step(0.6, hash(vec3(rc, 3.0))) * step(abs(fract(local.x * 120.0) - 0.5), 0.12);
        float marks = onBack * step(0.02, local.y) * step(local.y, 0.085) * step(abs(local.x), 0.03) * glyph;
        col = cloth + rune * marks * (0.8 + 1.6 * charge) * 1.6 + vec3(0.35, 0.08, 0.65) * rim * (0.7 + charge * 1.5);
    }
    float f = 1.0 - smoothstep(fade.x, fade.y, vback);
    gl_FragColor = vec4(clamp(col, 0.0, 1.0), 0.5 + 0.5 * clamp(a * f, 0.0, 1.0));
})";

// The rim pass for a glove: the body's colour as it is, its opacity, and the outline's
// antialiasing (how much of the pixel's neighbourhood is hand), as kRimFs does it.
inline const char *kGloveRimFs = R"(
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

}  // namespace handgloves
