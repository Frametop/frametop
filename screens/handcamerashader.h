// The camera hands' shaders (HANDS_VIEW_MODEL=camera): what ft-handview's GPU part draws them with
// (handview.cpp, Gpu::DrawCamera and the rim pass). handcamera.h has the cameras' side: the ring,
// which cameras see a hand, and the transforms these take as uniforms.
#pragma once

namespace handcamera {

// The camera hands (handcamera.h): the tracked hand's mesh (handmesh.h), `grow` metres fatter, each
// fragment coloured from the camera frame the hand was seen in. The scratch buffer the body pass
// draws into holds, per pixel: the picture's colour (grey from a tracking camera) and, in alpha,
// the opacity as 0.5 + 0.5 * opacity, so the rim pass still finds the hand (alpha 0.5 and up) for
// the outline's antialiasing. The core (kCameraCoreFs) goes into a buffer of its own: 1 where the
// hand's surface is, drawn only as fat as the picture is still whole (handcamera::Core). The rim
// pass (kCameraRimFs) fades the picture out by how far a pixel is from that core.
// What's fading out at the wrist is put behind the rest of the hand in depth (up to halfway to
// the far plane, the same place on screen): part clear, it still won the depth test in front of the
// palm with the wrist toward you, and the screen showed through the heel of the hand.
//
// Matched to Room View (handroom.h), `mvp` puts each point where Room View shows it, nearer and
// bigger than it is. Its depth stays the physical point's (`depthMvp`, the same eye without the
// match; `physical` 1): the shared space's things are drawn where they are (Gpu::Hide), so what
// hides what is decided at the hand's real distance. Turning the match off near them instead made
// the hand a tenth smaller at 40 cm every time a thing came near. Both vertex shaders below take
// these lines (GLSL ES 1.00 links one shader a stage, so they're the shaders' own text).
#define FT_PHYSICAL_DEPTH \
    "uniform mat4 depthMvp;\n" \
    "uniform float physical;\n" \
    "void physicalDepth(vec3 p) {\n" \
    "    if (physical < 0.5) return;\n" \
    "    vec4 d = depthMvp * vec4(p, 1.0);\n" \
    "    if (d.w > 1e-4) gl_Position.z = d.z / d.w * gl_Position.w;\n" \
    "}\n"
inline const char *kCameraVs = FT_PHYSICAL_DEPTH R"(
attribute vec3 pos;
attribute vec3 nrm;
attribute float back;
uniform mat4 mvp;
uniform vec3 eye;
uniform float grow;
uniform vec2 fade;
varying vec3 wp;
varying float vback;
void main() {
    vec3 p = pos + nrm * grow;
    // The extra shell gives the edge room to fade. Sample back along this eye's
    // ray at hand depth, or the baseline between camera and eye shifts the picture
    // sideways as grow increases. Keep the projected outline and depth test intact.
    wp = p + normalize(p - eye) * grow;
    vback = back;
    gl_Position = mvp * vec4(p, 1.0);
    physicalDepth(p);
    gl_Position.z += (gl_Position.w - gl_Position.z) * 0.5 * smoothstep(fade.x, fade.y, back);
})";
// The same surface's depth, true at the wrist too: what's of the shared space is in front of it or not
// (Gpu::Hide).
inline const char *kCameraDepthVs = FT_PHYSICAL_DEPTH R"(
attribute vec3 pos;
attribute vec3 nrm;
uniform mat4 mvp;
uniform float grow;
void main() {
    vec3 p = pos + nrm * grow;
    gl_Position = mvp * vec4(p, 1.0);
    physicalDepth(p);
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
// front of a hand held out along the arm). The far side of a piece (by its triangles' winding:
// handmesh.h) is discarded too: it only shows where the near side was cut away, and would put the
// picture's hand there a second time. And a
// camera only colours what falls in the rows of its texture that are this frame's (`rows`): the
// rest of the texture is whatever an older frame left there.
//
// A colour camera's frame (yuv.x: both cameras are) is two textures: its Y in camA and its Cb,Cr
// at half the size in uvA (Cb in the texture's brightness, Cr in its alpha), made RGB here
// (handcamera::YuvToRgb's numbers). Nothing lights the hand more than the room in it, so its key
// comes from the tracking cameras' frames the hand's pose was found in (irA, irB: handcamera::kUses),
// the same surface point through them; where neither sees it, no key. Unkeyed, the room showed
// round the fingers wherever the drawn hand was fatter than the real one (user, 2026-12-08: the
// black and white hands "are more accurate"). A pixel-sharp key punched holes in the colour
// picture where the IR one was dark (a knuckle's shadow, noise). The panel behind showed through
// as dots that came and went. Keep a dark pixel surrounded by hand, but don't grow the whole
// silhouette by `spreadI` pixels just because one neighbour is bright.
// Past the colour picture's edge (the tracking cameras see wider) the same tracking frames are the
// hand's picture too, grey, the two mixed over `kEdge` px inside it: a hand crossing the edge used to
// be all colour or all grey, and flashed from one to the other.
// The key only shapes the outline: inside the tracked hand (Params::solid in from its surface, drawn
// first into the core buffer's green) it never cuts. Over a panel a key hole showed the panel, in
// grey too (with the hand cut-outs on, a hole showed the room, your hand, so it went unseen).
inline const char *kCameraFs = R"(
precision highp float;
varying vec3 wp;
varying float vback;
uniform sampler2D camA;
uniform sampler2D camB;
uniform sampler2D uvA;
uniform sampler2D uvB;
uniform vec4 yuv;      // 1 for colour cameras; Y's offset, Y's scale, Cb,Cr's scale
uniform vec4 yuvk;     // R from Cr, G from Cb, G from Cr, B from Cb
uniform mat4 toA;      // room -> camera A's frame (+z out of the lens)
uniform mat4 toB;
uniform vec4 fA;       // fx fy cx cy
uniform vec4 fB;
uniform vec4 kA;       // k1..k4
uniform vec4 kB;
uniform vec4 sA;       // width, height, usable radius (px), 1 if there's a frame
uniform vec4 sB;
uniform vec4 rows;     // the rows that are this frame's: A's first and one past its last, B's
uniform vec3 look;     // gain A, gain B, key 0 off, 1 tight, 2 forgiving
uniform vec4 keyp;     // key lo, key hi, palm brightness A, B (0..1)
uniform vec2 fade;     // the wrist's end: fading from fade.x to fade.y behind the wrist (m)
uniform sampler2D irA; // a colour picture's key: the tracking cameras, as camA's uniforms say
uniform sampler2D irB;
uniform mat4 toIA;
uniform mat4 toIB;
uniform vec4 fIA;
uniform vec4 fIB;
uniform vec4 kIA;
uniform vec4 kIB;
uniform vec4 sIA;
uniform vec4 sIB;
uniform vec4 rowsI;
uniform float armLight;  // primary IR only, when both arm edges were visible
uniform vec2 palmI;    // the palm's brightness in each
uniform vec2 gainI;    // ...and its gain
uniform vec3 tintI;    // what their grey is tinted with, where it stands in for the colour
uniform vec4 edgeA, edgeB; // Cb,Cr hand/background discriminant and confidence per lens
uniform vec4 edgeSupport;  // forearm agreement A/B, lower reference luma A/B
uniform float spreadI; // radius (px) to check around a dark pixel in the IR picture
uniform sampler2D solid; // .g: 1 where the hand's solid middle is (the tracked surface, Params::solid inside it)
uniform vec3 solidp;     // 1 / its width, 1 / its height, 0 off, 1 tight, 2 forgiving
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
const float kEdge = 60.0;
float within(vec2 uv, vec4 s) {   // 0 at the picture's edge, 1 from kEdge px inside it
    vec2 d = min(uv, 1.0 - uv) * s.xy;
    return smoothstep(3.0, kEdge, min(d.x, d.y));
}
float irkey(sampler2D t, vec2 uv, vec4 s, vec2 rw, float palm) {
    vec2 thresholds = keyp.xy * max(palm, 0.02);
    float value = texture2D(t, uv).r;
    float limit = 0.21 * palm;
    if (spreadI < 0.5 || value >= thresholds.y + 0.75 * limit)
        return smoothstep(thresholds.x, thresholds.y, value);
    float low = value, high = value;
    vec2 d = spreadI / s.xy;
    float support = 0.0;
    float lo = (rw.x + 0.5) / s.y, hi = (rw.y - 0.5) / s.y;   // this frame's rows only
    for (int i = 0; i < 8; ++i) {
        float a = float(i) * 0.7853982;
        vec2 q = uv + vec2(cos(a), sin(a)) * d;
        q.y = clamp(q.y, lo, hi);
        float sampleY = texture2D(t, q).r;
        low = min(low, sampleY);
        high = max(high, sampleY);
        support += smoothstep(thresholds.x, thresholds.y, sampleY);
    }
    // On a high-contrast edge the normal key can flip within a fraction
    // of a texel. Use the ring's range to widen it there. Keep the 62.5%
    // point fixed, close to half opacity after squaring the key below.
    float extra = clamp(0.38 * (high - low) - 0.5 * (thresholds.y - thresholds.x), 0.0, limit);
    float centre = smoothstep(thresholds.x - 1.25 * extra, thresholds.y + 0.75 * extra, value);
    // A straight edge covers at most half the ring on its dark side.
    return max(centre, smoothstep(4.0, 6.0, support));
}
void main() {
    if (!gl_FrontFacing || vback > fade.y) discard;
    float l = 0.0, ref = 1.0, g = 1.0;
    vec2 cc = vec2(0.5);
    bool colour = yuv.x > 0.5;
    vec3 a = proj(toA, fA, kA, sA, rows.xy, wp), b = vec3(0.0), ia = vec3(0.0), ib = vec3(0.0);
    float much = 1.0;   // how much of the pixel is the colour picture's
    if (colour) {
        ia = proj(toIA, fIA, kIA, sIA, rowsI.xy, wp);
        ib = proj(toIB, fIB, kIB, sIB, rowsI.zw, wp);
        much = a.z > 0.5 ? within(a.xy, sA) : 0.0;
    }
    if (a.z < 0.5 || much < 1.0) {   // the other camera, where this one doesn't see it, or less far inside its picture
        b = proj(toB, fB, kB, sB, rows.zw, wp);
        float mb = !colour || b.z < 0.5 ? 0.0 : within(b.xy, sB);
        if (a.z > 0.5 && mb > much) a.z = 0.0;
        much = max(much, mb);
    }
    bool seen = a.z > 0.5 || b.z > 0.5, ir = ia.z > 0.5 || ib.z > 0.5;
    if (!seen && !ir) discard;
    if (!ir) much = 1.0;
    if (a.z > 0.5) {
        l = texture2D(camA, a.xy).r;
        if (yuv.x > 0.5) cc = texture2D(uvA, a.xy).ra;
        ref = keyp.z;
        g = look.x;
    } else if (seen) {
        l = texture2D(camB, b.xy).r;
        if (yuv.x > 0.5) cc = texture2D(uvB, b.xy).ra;
        ref = keyp.w;
        g = look.y;
    }
    float alpha = 1.0 - smoothstep(fade.x, fade.y, vback);
    float keyA = 1.0;
    // A forgiving margin reaches the visible rim. Keep its fractional
    // coverage so the protected edge moves smoothly over a dark desk.
    float coverage = solidp.z > 0.5 ? texture2D(solid, gl_FragCoord.xy * solidp.xy).g : 0.0;
    if (solidp.z < 1.5) coverage = coverage > 0.5 ? 1.0 : 0.0;
    // Let the image trim the estimated arm even inside the tube. Keep the
    // wrist joint solid so a shadow there cannot detach it from the hand.
    float armKey = smoothstep(0.018, 0.045, vback);
    if (look.z > 0.5 && (coverage < 1.0 || armKey > 0.0)) {
        // The sides of a curved arm can receive less IR than the palm.
        // Adjust only the arm and only on the lens that measured it.
        float level = colour ? palmI.x : ref;
        if (armLight > 0.0 && (colour || a.z > 0.5))
            level = mix(level, clamp(armLight, level * 0.55, level), armKey);
        if (!colour) keyA = smoothstep(keyp.x, keyp.y, l / max(level, 0.02));
        else if (ia.z > 0.5) keyA = irkey(irA, ia.xy, sIA, rowsI.xy, level);
        else if (ib.z > 0.5) keyA = irkey(irB, ib.xy, sIB, rowsI.zw, palmI.y);
        keyA *= keyA;
        // A bright table can pass the IR key. Follow the edge in the
        // actual colour frame when both regions have distinct colours.
        // Protect the solid centre and wrist, and leave the wide reference alone.
        if (colour && seen && ir) {
            vec4 edge = a.z > 0.5 ? edgeA : edgeB;
            float arm = a.z > 0.5 ? edgeSupport.x : edgeSupport.y;
            float low = max(0.02, a.z > 0.5 ? edgeSupport.z : edgeSupport.w);
            float weight = edge.w * much * mix(1.0, arm, armKey);
            // A watch or a deep shadow can be much darker than either sample.
            weight *= smoothstep(0.65, 0.88, l / low);
            float matte = smoothstep(0.23, 0.67, dot(edge.xy, cc) + edge.z);
            keyA = mix(keyA, matte, weight * (matte > keyA ? 0.45 : 1.0));
        }
        keyA = mix(keyA, 1.0, coverage * (1.0 - armKey));
        alpha *= keyA;
    }
    if (alpha < 0.03) discard;
    float le = yuv.x > 0.5 ? l : mix(max(l, ref * 0.9), l, keyA);
    vec3 rgb = vec3(le);
    if (yuv.x > 0.5) {
        float y = (le - yuv.y) * yuv.z;
        vec2 c = (cc - 0.50196) * yuv.w;
        rgb = vec3(y + yuvk.x * c.y, y + yuvk.y * c.x + yuvk.z * c.y, y + yuvk.w * c.x);
    }
    rgb *= g;
    if (much < 1.0) {
        float li = ia.z > 0.5 ? texture2D(irA, ia.xy).r : texture2D(irB, ib.xy).r;
        float lp = ia.z > 0.5 ? palmI.x : palmI.y;
        rgb = mix(mix(max(li, lp * 0.9), li, keyA) * (ia.z > 0.5 ? gainI.x : gainI.y) * tintI, rgb, much);
    }
    gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 0.5 + 0.5 * clamp(alpha, 0.0, 1.0));
})";

// The core: the same surface (kCameraVs, a smaller `grow`), every pixel of it, into its own
// buffer and without depth. It ends where the wrist's fade does.
inline const char *kCameraCoreFs = R"(
precision highp float;
varying float vback;
uniform vec2 fade;
void main() {
    if (vback > fade.y) discard;
    gl_FragColor = vec4(1.0);
})";

// The camera hands' second pass: the picture tinted, its opacity, the outline's antialiasing (how
// much of the pixel's neighbourhood is hand), as kRimFs does it, and the soft edge. The edge: how
// much of the nearby core is visible, sampled on two rings. Weight the nearer ring most so
// two fingers across a gap don't add up to a solid patch of hand. A small hollow between curled
// fingers can still fill in when the core surrounds it on almost all sides. A fingertip's round
// end covers a little less than a straight side, so "whole" is 0.45 of the weighted samples.
inline const char *kCameraRimFs = R"(
precision highp float;
uniform sampler2D tex;
uniform sampler2D core;
uniform vec4 box;
uniform vec2 texel;
uniform vec3 hue;      // the picture times this
uniform float colourEdge;
uniform float probe;   // radius for sampling foreground and background in texels
uniform float soft;    // the edge's width in texels; under 0.5: none
uniform sampler2D backing;   // where it's drawn (handbackinggpu.h), when `backed` is 1
uniform float backed;
varying vec2 uv;
vec4 at(vec2 d) { return texture2D(tex, clamp(uv + d * texel, box.xy, box.zw)); }
float in_core(vec2 d) { return texture2D(core, clamp(uv + d * texel, box.xy, box.zw)).r; }
// Follow the observed boundary, even when the room is brighter than a
// finger. The mesh supplies an inward direction and a depth. Learn the
// two colours independently at each pixel, along this part of the edge.
vec3 feature(vec3 rgb) {
    float y = dot(rgb, vec3(0.299, 0.587, 0.114));
    return vec3(y, (rgb.r - y) * 1.6, (rgb.b - y) * 1.6);
}
float traceEdge(vec4 pixel, vec2 d, float prior, float inside) {
    vec2 side = vec2(-d.y, d.x) * 0.30;
    // The proportion of the outer ring inside the seed estimates how
    // far this pixel is from its edge. Centre the probes on that edge.
    vec2 centre = d * (0.5 - inside) * 1.65;
    vec3 fg = vec3(0.0), bg = vec3(0.0);
    float nf = 0.0, nb = 0.0, energy = 0.0, clear = 0.0;
    for (int i = -1; i <= 1; ++i) {
        vec2 offset = centre + float(i) * side;
        // Between fingers the far probe can land on the next finger.
        // Look closer for the gap, still requiring an outside sample.
        vec2 outAt = offset - d;
        float other = in_core(outAt);
        if (colourEdge > 0.5 && other > 0.5) {
            outAt = offset - 0.36 * d;
            other = in_core(outAt);
        }
        vec4 a = at(d + offset), b = at(outAt);
        float f = smoothstep(0.78, 0.96, a.a) * in_core(d + offset);
        float g = smoothstep(0.51, 0.69, b.a) * (1.0 - other);
        vec3 af = feature(a.rgb), bf = feature(b.rgb);
        fg += af * f;
        bg += bf * g;
        nf += f;
        nb += g;
        clear += 1.0 - smoothstep(0.1, 0.52, b.a);
        energy += dot(af, af) * f + dot(bf, bf) * g;
    }
    if (nf < 1.3) return prior;
    // The infrared key discards dark background before this pass. In
    // that case follow the visible run from the seed, without treating
    // a missing sample as a measured colour.
    vec4 nextIn = at(d * 0.36);
    if (nb < 1.3) {
        vec3 delta = feature(pixel.rgb) - fg / nf;
        float agree = 1.0 - smoothstep(0.001, 0.012, dot(delta, delta));
        float connected = smoothstep(0.72, 0.97, min(pixel.a, nextIn.a));
        return max(prior, agree * connected * smoothstep(1.8, 2.9, clear) *
                          smoothstep(1.3, 2.7, nf) * smoothstep(0.16, 0.39, inside));
    }
    fg /= nf;
    bg /= nb;
    float variance = max(0.0, (energy - nf * dot(fg, fg) - nb * dot(bg, bg)) / (nf + nb));
    vec3 axis = fg - bg, v = feature(pixel.rgb) - bg;
    float gap = dot(axis, axis);
    float fraction = clamp(dot(v, axis) / max(gap, 0.0001), 0.0, 1.0);
    vec3 error = v - fraction * axis;
    float noise = 0.0016 + variance + dot(error, error);
    float confidence = smoothstep(1.0, 5.0, gap / noise) * smoothstep(1.3, 2.7, min(nf, nb));
    // Anchor the transition to the interior. Only a continuous run of
    // pixels resembling the interior may extend a finger, and vice versa.
    float along = dot(feature(nextIn.rgb) - bg, axis) / max(gap, 0.0001);
    float away = dot(feature(at(-d * 0.36).rgb) - bg, axis) / max(gap, 0.0001);
    float matte = smoothstep(0.18, 0.87, fraction);
    float add = smoothstep(0.48, 0.85, along) * smoothstep(0.14, 0.38, inside);
    float cut = (1.0 - smoothstep(0.18, 0.60, away)) * (1.0 - smoothstep(0.51, 0.73, inside));
    return mix(prior, matte, confidence * (matte > prior ? add : cut));
}
void main() {
    vec4 c = texture2D(tex, uv);
    // clear, but coloured as it was: SteamVR mixes a pixel's colour with its neighbours', and black
    // ones made a dark line along the edge of a thing in front of the hand
    if (c.a < 0.25) { gl_FragColor = vec4(c.rgb * hue, 0.0); return; }
    // Count visible neighbours, not merely fragments that survived the
    // depth pass. Isolated background specks otherwise act like solid hand.
    float cov = 2.0, support = 0.0;
    vec4 local = vec4(0.0);
    for (int i = 0; i < 8; ++i) {
        float a = float(i) * 0.7853982;
        vec4 sampleAt = at(vec2(cos(a), sin(a)) * (soft >= 0.5 ? 1.35 : 0.7));
        float neighbour = sampleAt.a;
        local += vec4(sampleAt.rgb, 1.0) * smoothstep(0.49, 0.8, neighbour);
        cov += step(0.25, neighbour);
        support += smoothstep(0.53, 0.77, neighbour);
    }
    float whole = 1.0;
    if (soft >= 0.5) {
        float inner = 0.0, outer = 0.0;
        vec2 inward = vec2(0.0), nearIn = vec2(0.0);
        for (int i = 0; i < 8; ++i) {
            float a = (float(i) + 0.5) * 0.7853982;
            vec2 dir = vec2(cos(a), sin(a));
            float seed = in_core(dir * soft * 0.28);
            inner += seed;
            nearIn += dir * seed;
        }
        for (int i = 0; i < 12; ++i) {
            float a = float(i) * 0.5235988;
            vec2 dir = vec2(cos(a), sin(a));
            float seed = in_core(dir * soft * 0.80);
            outer += seed;
            inward += dir * seed;
        }
        whole = smoothstep(0.0, 0.45, 0.10 * in_core(vec2(0.0)) + 0.74 * inner / 8.0 + 0.16 * outer / 12.0);
        whole = max(whole, smoothstep(0.72, 0.92, outer / 12.0));
        // A neighbour across a narrow gap can cancel or reverse the
        // outer ring's normal. Prefer the near ring at that boundary.
        float inside = outer / 12.0;
        if (colourEdge > 0.5 && dot(nearIn, nearIn) > 1.0 && dot(inward, inward) < 6.25) {
            inward = nearIn;
            inside = mix(0.5, inner / 8.0, 0.35);
        }
        if (probe > 0.5 && dot(inward, inward) > 0.5) {
            vec2 d = normalize(inward) * probe;
            vec3 shade = (local.rgb + 6.0 * c.rgb) / (local.w + 6.0);
            whole = traceEdge(vec4(shade, c.a), d, whole, inside);
        }
        // Keep a continuous rim at a well-supported edge. Increasing the
        // sampling radius alone shaves a strip off both sides of a finger.
        cov = max(cov, min(10.0, 2.0 + 1.45 * support));
        whole *= smoothstep(1.0, 3.0, support);
    }
    // The backing is half resolution. Keep its linear taps in this eye.
    vec2 panel = clamp(uv, box.xy + texel, box.zw - texel);
    gl_FragColor = vec4(c.rgb * hue, (cov / 10.0) * clamp(c.a * 2.0 - 1.0, 0.0, 1.0) * whole * mix(1.0, texture2D(backing, panel).a, backed));
})";

// Resolve the silhouette in the same frame. Suppress single-pixel islands
// and pinholes, leaving an edge with support on either side alone. When
// the key discarded a pixel entirely, restore colour as well as opacity
// only inside the tracked shape and surrounded by a continuous ring.
inline const char *kResolveFs = R"(
precision highp float;
uniform sampler2D mask;
uniform sampler2D source;
uniform sampler2D interior;
uniform float repair;
uniform float colourEdge;
uniform sampler2D backing;
uniform float backed;
varying vec2 uv;
uniform vec4 box;
uniform vec2 texel;
void main() {
    vec2 p = gl_FragCoord.xy * texel;
    vec2 panel = clamp(uv, box.xy + texel, box.zw - texel);
    vec4 c = texture2D(mask, p);
    bool missing = texture2D(source, p).a < 0.51;
    if (missing) {
        if (repair > 0.5 && texture2D(interior, p).r > 0.9 && c.a < 0.5) {
            vec4 ring = vec4(0.0);
            float weakest = 1.0;
            for (int i = 0; i < 12; ++i) {
                float a = float(i) * 0.5235988;
                vec2 at = p + 2.75 * vec2(cos(a), sin(a)) * texel;
                vec4 tap = texture2D(mask, clamp(at, box.xy, box.zw));
                weakest = min(weakest, tap.a);
                ring += tap;
            }
            float allowed = mix(1.0, texture2D(backing, panel).a, backed);
            c = mix(c, ring / 12.0, smoothstep(0.52, 0.88, weakest) * allowed);
        }
        if (colourEdge < 0.5 || c.a > 0.5) { gl_FragColor = c; return; }
    }
    float support = 0.0;
    vec2 inward = vec2(0.0);
    for (int i = 0; i < 8; ++i) {
        float a = float(i) * 0.7853982;
        vec2 dir = vec2(cos(a), sin(a));
        vec2 at = p + 1.45 * dir * texel;
        vec4 tap = texture2D(mask, clamp(at, box.xy, box.zw));
        support += tap.a;
        inward += dir * tap.a;
    }
    if (!missing) {
        // A small opening in a panel is still an opening.
        float allowed = mix(1.0, texture2D(backing, panel).a, backed);
        // At a straight boundary the ring is half covered. Use its
        // fractional coverage for a smooth, roughly one-pixel transition.
        // Opposing edges in a gap cancel, as do the taps around a hole.
        float edge = smoothstep(1.0, 3.0, dot(inward, inward));
        c.a = mix(c.a, smoothstep(2.5, 5.5, support), 0.75 * edge * smoothstep(0.9, 1.0, allowed));
        c.a = clamp(c.a, allowed * smoothstep(4.5, 7.3, support), smoothstep(1.35, 4.0, support));
    }
    // SteamVR filters straight RGB across the silhouette, including
    // transparent texels. Borrow colour from the opaque side. Where the
    // two sides differ clearly, fade pixels that match the background.
    if (colourEdge > 0.5 && c.a < 0.99 && dot(inward, inward) > 0.15) {
        vec2 d = normalize(inward) * texel;
        vec4 hand = texture2D(mask, clamp(p + d * 3.5, box.xy, box.zw));
        vec4 room = texture2D(mask, clamp(p - d * 2.0, box.xy, box.zw));
        float edge = smoothstep(0.75, 0.98, hand.a) * (1.0 - smoothstep(0.78, 0.99, c.a));
        vec3 axis = hand.rgb - room.rgb;
        float gap = dot(axis, axis);
        float confidence = smoothstep(0.008, 0.05, gap) * (1.0 - smoothstep(0.15, 0.55, room.a));
        float fraction = dot(c.rgb - room.rgb, axis) / max(gap, 0.0001);
        c.a *= mix(1.0, smoothstep(0.10, 0.68, fraction), edge * confidence);
        c.rgb = mix(c.rgb, hand.rgb, edge);
    }
    gl_FragColor = c;
})";

}  // namespace handcamera
