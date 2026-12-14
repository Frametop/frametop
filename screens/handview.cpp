// ft-handview: your hands, drawn. In SteamVR Home, the dashboard, Frametop's panels
// over the void, and (HANDS_VIEW_ROOMVIEW=1, the default) with Room View on too, it draws each
// tracked hand over everything: a 3D hand model posed by the tracked skeleton (handskin.h; which
// model, HANDS_VIEW_MODEL: handmodels.h's), in one of three looks (HANDS_VIEW_STYLE, handstyle.h):
// ghost, light and see-through, glowing toward its edges, solid, a matte light hand lit from
// above with a soft rim light, or quest, the Quest's own look: dark grey, outlined, its thumb and
// index finger turning light blue as they pinch, or a glove look (galaxy, cosmos, nebula, blackhole,
// celestial, milkyway, rainbow, neon, chrome, xray, anime, ninja: handgloves.h). With Room View on, ft-screens also cuts a hole for each hand in the
// panels (handcut.h), and the drawn hand floats over the real one. HANDS_VIEW_MODEL=robot draws a
// robot hand built in code from the skeleton (handrobot.h), capsules the older hand of tubes from
// the matte's pieces (handmesh.h). HANDS_VIEW_MODEL=camera draws your real hands instead, from
// the headset's own tracking cameras (handcamera.h): the tracked hand's surface, each point coloured
// from the camera frame the hand was seen in, at its real depth for each eye.
//
//   ft-handview [--status S] [--res PX] [--demo] [--seconds S]
//   ft-handview --snapshot FILE.png [--res PX] [--seconds S] [--colour] [--solids | --backed]
//   ft-handview --thumb FILE.png [--res PX]
//   ft-handview --record-fit
//   ft-handview --models
//
//   --status S   every S seconds a line to the log: Room View, each hand, renders and their cost, and
//                the time from the cameras to the eyes, stage by stage (handtiming.h)
//   --res PX     each eye's half of a hand's buffer, PX square (live camera 512, otherwise 320)
//   --demo       two slowly opening and turning hands 45 cm ahead of where your head is at the start,
//                whatever Room View, the tracking or the helper say (trying the look, the cost)
//   --snapshot   no SteamVR: draws demo poses (open, palm away, palm up, fist, point, pinch, spread)
//                of both hands offscreen, each eye's half, into a PNG (left hands over dark, right
//                over light), then draws both hands 30 times a second for S seconds (default 5) and
//                prints the CPU it took, per draw and of one core, and the wait for the GPU after
//                (--colour: the camera hands from a made-up colour camera's picture, handcamerademo.h;
//                --solids: a box through each one's right side, handsoliddemo.h;
//                --backed: the box twice as far off instead, and the camera hands drawn only over it, as with
//                Room View on, handbackinggpu.h)
//   --thumb      no SteamVR: the model's right hand, open, its back to you, PX square over nothing
//                (a PNG with alpha): the model's picture in Settings
//   --models     the models there are, a line each: its name, a tab, bundled|own|built (own: from
//                your avatars folder, handmodels.h; built: drawn from the skeleton in code)
//
// The hands come from ft-hands' shared files, as ft-screens reads them (handcut::Hands, in the
// standing universe), moved ahead to when what's drawn reaches the eyes (handtiming.h: the vsync the
// buffer makes, plus SteamVR's time to photons). A hand holding a
// controller isn't drawn: the pointer helper's word ("hands <L> <R> <allowed>" on @ft_handview,
// as on @ft_screens), and while the helper is silent, a hand within 15 cm of its side's controller.
// Not in VR games: the input relay's $XDG_RUNTIME_DIR/frametop-hands/in-game says one runs, and the
// game draws its own hands (user, 2026-12-06: drawing over The Light Brigade hung the GPU, again and
// again, until the game lost its device).
//
// Each hand has an overlay of its own (handmesh.h): a square at the hand, facing the head, side by
// side, one half per eye. A hand is drawn again for each new hands frame, and once a display frame
// while it moves (it's predicted on between the tracking's frames), waking just in time for the next
// frame the compositor composes (handtiming.h), and its buffer goes up as soon as the GPU is done with
// it. Drawn with the GPU (EGL on GBM, GLES 2) into buffers SteamVR imports as
// they are (DMA-BUF, IVRIPCResourceManagerClient). Two passes: the body into a scratch buffer
// (with depth, so only the surface nearest the eye: how squarely it faces the eye, the fade, the
// light from above, the fingertips), the model's wrist end capped there (kCapFs), then the colour
// from it into the overlay's buffer: a soft fresnel rim where the surface turns away, the
// fingertips' glow, the outline smoothed, and (quest) an outline drawn round it.
//
// Room View: roomview.h. HANDS_ROOMVIEW=auto|on|off in ~/.config/frametop.conf forces it.
// Settings (~/.config/frametop.conf): HANDS_VIEW_MODEL ultraleap|asset|babylon|mrtk3|godot|mrtk2|robot|capsules
// (screens/assets/hands/README.md), camera (your real hands, handcamera.h) or one of your own (handmodels.h: a model ft-model-import put in
// your avatars folder, by its file's name), HANDS_VIEW_STYLE ghost|solid|quest or a glove look,
// HANDS_VIEW_ROOMVIEW 1|0 (draw with Room View on too), HANDS_VIEW_SMOOTH 1|0 and HANDS_VIEW_HOLD S
// (handhold.h: each frame blended in, a lost hand held still S seconds (3), a misread jump held off),
// HANDS_VIEW_COLOR 1|0 (the camera hands in colour while the colour module's cameras run: handcamera.h),
// HANDS_VIEW_CAMERA_ROOM 1|0 (the camera hands over the room's picture too with Room View on, not only
// where a panel is behind them: handbacking.h; default 0), HANDS_VIEW_BEND 1|0 (a model hand stops at
// the shared space's things instead of going through them: handbend.h; default 1).
// Commands (datagrams on @ft_handview, replies to the sender):
//   hands <L> <R> <allowed>   the pointer helper's word: each side hand|controller|off
//   roomview auto|on|off      force Room View's state (auto: detect it) -> "ok <on|off> (<why>)"
//   model <name>|robot|capsules|camera  the hand model, style ghost|solid|quest|<glove> its look, inroom 1|0 drawing with
//                             Room View on, girth 0.7-1.6 how thick a model's fingers and palm are
//                             (live, until a restart) -> "ok". model reads your
//                             avatars folder again first, so a model just imported is there
//   models                    reads the folder again -> "ok <every model's name, | between>"
//   state                     -> "ok <the status line>"
//   camera tight on|off|margin <mm>|grow <mm>|soft <mm>|arm on|off|wrist <from mm> <to mm>|key <lo> <hi>|key off|key spread <px>|solid <mm>|solid off|gain <x>|gain auto|
//          bright <0-1>|tint <r> <g> <b>|colour on|off|yuv 601|709 full|tv|cgain <x>|lag <ms>|room on|off|match on|off|trace on|off
//                             the camera hands' look, live (handcamera::Params) -> "ok"
//   backing <n> ...           ft-screens' word: the panels a camera hand is drawn over with Room View on
//                             (handbacking.h); no reply
//   solids ...                ft-space's word: the shared space's things round the hands, which a hand
//                             is drawn over too, and which hide what of it is behind them (handsolids.h); no reply
//   slack <mm>                how far into one of those a hand goes before it's hidden -> "ok"
//   cut tint on|off           paints what those cut out of a hand red instead, the hand left whole -> "ok"
//   hpose ...                 ft-space's word: how a drawn hand's to bend where it meets those (handpose.h,
//                             handbend.h); no reply
//   bend on|off               whether model hands bend so (HANDS_VIEW_BEND; live, until a restart) -> "ok"
//   flash                     both drawn hands pulse cyan for half a second: a flag was taken
//                             (`ft-handsctl flag`, hands/README.md) -> "ok <hands shown>"
//   poses <S>                 the head's poses over the last S seconds (at most 20; kept 30 times a
//                             second) -> "ok" and a line each: "<CLOCK_MONOTONIC ns> <3x4 row-major,
//                             standing universe>" (ft-handsctl saves them with a flag)
#include "../conf/ftsock.h"
#include "../conf/ft_pinlock.h"
#include "../conf/vrdevices.h"
#include "gpuctx.h"
#include "handcameraarm.h"
#include "handcamerademo.h"
#include "handcamerafeed.h"
#include "handcamerashader.h"
#include "handbacking.h"
#include "handcut.h"
#include "handfitguide.h"
#include "handfitsample.h"
#include "handgloves.h"
#include "handbend.h"
#include "handhold.h"
#include "handmesh.h"
#include "handroom.h"
#include "handskin.h"
#include "handsoliddemo.h"
#include "handsolidgpu.h"
#include "handbackinggpu.h"
#include "handstyle.h"
#include "handglide.h"
#include "handtiming.h"
#include "handmodels.h"
#include "handrobot.h"
#include "rendernode.h"
#include "roomview.h"
#include "vroutput.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>
#include <vector>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace {

using handcut::Mat;

volatile sig_atomic_t g_stop = 0;
void Stop(int) { g_stop = 1; }

int64_t MonoNs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

double CpuSeconds() {
    rusage r;
    getrusage(RUSAGE_SELF, &r);
    return r.ru_utime.tv_sec + r.ru_stime.tv_sec + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e6;
}

// ------------------------------------------------------------------------------------ GPU

// The body: how squarely the surface faces the eye (the second pass's fresnel), the fade toward
// the forearm, the light from above, and how near a fingertip, into the scratch buffer. Only the
// surface nearest the eye lands there (depth), so a see-through hand shows its front and nothing
// inside it. The capsules' mesh comes posed (handmesh.h); the model is skinned here (kSkinVs).
const char *kBodyVs = R"(
attribute vec3 pos;
attribute vec3 nrm;
attribute float back;
uniform mat4 mvp;
uniform vec3 eye;
uniform vec3 tips[5];
uniform float tipw[5];   // how much each glows (handstyle::Tips)
uniform float reach;
varying vec3 vn;
varying vec3 vv;
varying float vback;
varying float vtip;
float tipness(vec3 p) {
    float t = 0.0;
    for (int i = 0; i < 5; ++i) t = max(t, tipw[i] * (1.0 - smoothstep(0.003, reach, distance(p, tips[i]))));
    return t;
}
void main() {
    gl_Position = mvp * vec4(pos, 1.0);
    vn = nrm;
    vv = eye - pos;
    vback = back;
    vtip = tipness(pos);
})";
// The model (handasset.h), skinned: each vertex moved by up to four of its joints' matrices
// (handskin::Pose, model -> room), blended by its weights. `back` is worked out here: how far
// behind the tracked wrist, along the hand.
const char *kSkinVs = R"(
attribute vec3 pos;       // the model's units (kPosStep)
attribute vec3 nrm;
attribute vec4 joints;
attribute vec4 weights;
uniform vec4 bones[75];   // 25 joints' 3x4 matrices, a row each
uniform float posStep;
uniform mat4 mvp;
uniform vec3 eye;
uniform vec3 wrist;
uniform vec3 fwd;
uniform vec3 tips[5];
uniform float tipw[5];   // how much each glows (handstyle::Tips)
uniform float reach;
varying vec3 vn;
varying vec3 vv;
varying float vback;
varying float vtip;
vec3 apply(float j, vec4 p) {
    int k = int(j + 0.5) * 3;
    return vec3(dot(bones[k], p), dot(bones[k + 1], p), dot(bones[k + 2], p));
}
float tipness(vec3 p) {
    float t = 0.0;
    for (int i = 0; i < 5; ++i) t = max(t, tipw[i] * (1.0 - smoothstep(0.003, reach, distance(p, tips[i]))));
    return t;
}
void main() {
    vec4 p = vec4(pos * posStep, 1.0), n = vec4(nrm, 0.0);
    vec3 sp = weights.x * apply(joints.x, p) + weights.y * apply(joints.y, p) + weights.z * apply(joints.z, p) +
              weights.w * apply(joints.w, p);
    vec3 sn = weights.x * apply(joints.x, n) + weights.y * apply(joints.y, n) + weights.z * apply(joints.z, n) +
              weights.w * apply(joints.w, n);
    gl_Position = mvp * vec4(sp, 1.0);
    vn = sn;
    vv = eye - sp;
    vback = dot(wrist - sp, fwd);
    vtip = tipness(sp);
})";
// The robot (handrobot.h): each vertex moved by its segment's matrix, its end-fixed ones along
// the bone by its length (the shell's middle takes it up), the x and y scales on the palm.
const char *kRobotVs = R"(
attribute vec3 pos;    // in its segment's frame (handrobot::Vertex)
attribute vec3 nrm;
attribute vec3 info;   // its segment, 1 if fixed to the bone's end, its material
uniform vec4 segs[64]; // 16 segments: a 3x4 matrix (a row each), then (length, x scale, y scale, 0)
uniform mat4 mvp;
uniform vec3 eye;
varying vec3 vn;
varying vec3 vv;
varying float vmat;
void main() {
    int k = int(info.x + 0.5) * 4;
    vec4 g = segs[k + 3];
    vec4 l = vec4(pos.x * g.y, pos.y * g.z, pos.z + info.y * g.x, 1.0);
    vec3 p = vec3(dot(segs[k], l), dot(segs[k + 1], l), dot(segs[k + 2], l));
    vec4 n = vec4(nrm.x / g.y, nrm.y / g.z, nrm.z, 0.0);
    vn = vec3(dot(segs[k], n), dot(segs[k + 1], n), dot(segs[k + 2], n));
    vv = eye - p;
    vmat = info.z;
    gl_Position = mvp * vec4(p, 1.0);
})";
// Its body: r how squarely it faces the eye, g a highlight (a light above, a little to the eye's
// side), b the light from above (wrapped), a its material (0.5 shell, 0.625 joint, 0.75 accent,
// 0.875 line). Nothing fades: the cuff is closed.
const char *kRobotFs = R"(
precision highp float;
varying vec3 vn;
varying vec3 vv;
varying float vmat;
void main() {
    vec3 n = normalize(vn), v = normalize(vv);
    vec3 h = normalize(normalize(vec3(0.25, 1.0, 0.35)) + v);
    float spec = pow(max(dot(n, h), 0.0), 28.0);
    gl_FragColor = vec4(abs(dot(n, v)), spec, 0.5 + 0.5 * n.y, 0.5 + 0.125 * floor(vmat + 0.5));
})";
// Out: r how squarely it faces the eye, g the fade (1 drawn, 0 gone), b the light from above,
// a 0.5 and up where there's hand, up to 1 at a fingertip.
const char *kBodyFs = R"(
precision highp float;
uniform vec2 fade;   // vback where the fade starts and where it's gone (nothing past that)
uniform float open;  // 1: the mesh is open at the wrist (the model)
varying vec3 vn;
varying vec3 vv;
varying float vback;
varying float vtip;
void main() {
    if (vback > fade.y) discard;
    vec3 n = normalize(vn), v = normalize(vv);
    float facing = abs(dot(n, v));
    // above (the room's up), wrapped round so the underside is dimmer, not dark
    float light = 0.5 + 0.5 * (gl_FrontFacing ? n.y : -n.y);
    float f = 1.0 - smoothstep(fade.x, fade.y, vback);
    // the model's inside, seen through its open wrist end: clear (the cap pass covers it)
    if (!gl_FrontFacing) f *= 1.0 - open;
    gl_FragColor = vec4(facing, f, light, 0.5 + 0.5 * vtip);
})";

// The model's open wrist end, capped: where the eye looks into the hand through the cut the
// fade makes (the stencil counts the hand's surfaces along each view: +1 each front face, -1 each
// back face, so a view in through the cut comes out below 0), the cut plane's disc, its middle
// softly there and its edge gone as the wrist around it. Without it a hand pointing away shows
// its inside: a hollow tube, and the fingertips of a fist through the palm.
const char *kCapVs = R"(
attribute vec2 pos;
varying vec2 ndc;
void main() {
    ndc = pos * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
})";
const char *kCapFs = R"(
precision highp float;
uniform mat4 inv;      // clip space -> the room (this eye's)
uniform vec3 centre;   // the cut's middle, its normal (along the hand)
uniform vec3 axis;
uniform vec3 u;        // and its ellipse's axes, over their radii
uniform vec3 v;
uniform vec2 look;     // r: how squarely it faces the eye, g: its opacity in the middle
varying vec2 ndc;
void main() {
    vec4 a = inv * vec4(ndc, -1.0, 1.0), b = inv * vec4(ndc, 1.0, 1.0);
    vec3 pa = a.xyz / a.w, d = b.xyz / b.w - pa;
    vec3 x = pa + d * (dot(centre - pa, axis) / dot(d, axis)) - centre;
    float r = length(vec2(dot(x, u), dot(x, v)));
    gl_FragColor = vec4(look.x, look.y * (1.0 - smoothstep(0.6, 1.1, r)), 0.75, 0.5);
})";

// The second pass, from the scratch buffer: the hand's colour and opacity, a soft fresnel rim
// where its surface turns away from the eye, a glow at the fingertips, and the outline's
// antialiasing (how much of the pixel's neighbourhood is hand). Outside the hand: nothing.
const char *kRimVs = R"(
attribute vec2 pos;
uniform vec4 box;   // this eye's half, in texture coordinates: x0 y0 x1 y1
varying vec2 uv;
void main() {
    // Rasterization already lands on pixel centres. The inset box is
    // for clamping neighbouring samples, not scaling the whole image.
    uv = vec2(0.5 * (step(0.5, box.x) + pos.x), pos.y);
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
})";
const char *kRimFs = R"(
precision highp float;
uniform sampler2D tex;
uniform vec4 box;
uniform vec2 texel;
uniform float body;       // the body's opacity, facing the eye
uniform vec3 base;        // its colour
uniform float shade;      // how much darker away from the light
uniform float fres;       // how strong the rim (fresnel)
uniform float rimPow;     // and how tight to the edges
uniform vec3 glow;        // the rim's colour
uniform float tip;        // how much the fingertips glow
uniform vec3 tint;        // and in what colour
uniform vec4 line;        // the drawn outline's colour and opacity (0: none)
uniform float lineW;      // and its width, in texels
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
    float rim = fres * pow(1.0 - c.r, rimPow);
    float t = tip * clamp(c.a * 2.0 - 1.0, 0.0, 1.0);
    float edge = clamp(rim + t, 0.0, 1.0);
    vec3 rgb = mix(base * (1.0 - shade + shade * c.b), mix(glow, tint, t / max(rim + t, 1e-4)), edge);
    float alpha = (cov / 10.0) * c.g * mix(body, 0.95, edge);
    if (line.a > 0.0) {   // how much of a ring lineW out is hand: less than all of it near the outline
        float inside = 0.0;
        for (int i = 0; i < 8; ++i) {
            float a = float(i) * 0.7853982;
            inside += hand(vec2(cos(a), sin(a)) * lineW);
        }
        float o = smoothstep(0.0, 0.25, 1.0 - inside / 8.0);
        rgb = mix(rgb, mix(line.rgb, tint, t), o);
        alpha = mix(alpha, (cov / 10.0) * c.g * line.a, o);
    }
    gl_FragColor = vec4(rgb, alpha);
})";

// The robot's second pass: each material's colour and opacity, the shells and joints lit (and
// shining), the accents glowing, the same fresnel rim and outline as the models'.
const char *kRobotRimFs = R"(
precision highp float;
uniform sampler2D tex;
uniform vec4 box;
uniform vec2 texel;
uniform vec3 shell;      // the shells' colour
uniform vec3 dark;       // the joints' and the core's
uniform vec3 accent;     // the glowing accents'
uniform vec4 opacity;    // each material's: shell, joint, accent, line
uniform vec2 shine;      // the highlight's strength: shell, joint
uniform float shade;     // how much darker away from the light
uniform float fres;      // the rim
uniform float rimPow;
uniform vec3 glow;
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
    float m = floor((c.a - 0.5) * 8.0 + 0.5);
    float lit = 1.0 - shade + shade * c.b;
    vec3 rgb;
    float op, rim = fres * pow(1.0 - c.r, rimPow);
    if (m < 0.5) rgb = shell * lit + shine.x * c.g, op = opacity.x;
    else if (m < 1.5) rgb = dark * lit + shine.y * c.g, op = opacity.y;
    else if (m < 2.5) rgb = accent * (0.85 + 0.25 * c.r) + 0.15 * c.g, op = opacity.z, rim = 0.0;
    else rgb = mix(dark, shell, 0.3) * lit, op = opacity.w;
    gl_FragColor = vec4(mix(rgb, glow, rim), (cov / 10.0) * mix(op, 0.95, clamp(rim, 0.0, 1.0)));
})";

// Nothing but depth (Gpu::DrawCamera).
const char *kDepthFs = R"(
precision mediump float;
void main() { gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0); })";

unsigned Shader(GLenum type, const char *src) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "handview: shader: %s\n", log);
    }
    return s;
}

unsigned Program(const char *vs, const char *fs, std::initializer_list<const char *> attribs) {
    const GLuint p = glCreateProgram();
    glAttachShader(p, Shader(GL_VERTEX_SHADER, vs));
    glAttachShader(p, Shader(GL_FRAGMENT_SHADER, fs));
    GLuint i = 0;
    for (const char *a : attribs) glBindAttribLocation(p, i++, a);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        std::fprintf(stderr, "handview: program: %s\n", log);
        return 0;
    }
    return p;
}

// One buffer SteamVR shows (vroutput.h), or an offscreen one to read back (--snapshot).
struct Output : vroutput::Buffer {
    GLuint tex = 0;        // an offscreen one's
    handmesh::Quad quad;   // what it was drawn for
    int64_t captureNs = 0;   // a camera hand's: when the cameras saw its picture (0: moved by handglide.h only then)
};

// A look (HANDS_VIEW_STYLE): handstyle.h.
using handstyle::Style;

// The model's wrist end where the fade cuts it (the cap): the cut's middle, its normal (along
// the hand, toward the fingers), and an ellipse in it: its axes over their radii (1/m). !ok: no cap.
struct Cut {
    float centre[3], axis[3], u[3], v[3];
    bool ok = false;
};
constexpr float kSlackM = 0.003f;   // a hand goes this far into one of the shared space's things before it's hidden
constexpr float kModelFade[2] = {-0.035f, -0.004f};   // the model's fade: vback from its start to the cut
constexpr float kCapOpacity = 0.9f;                     // the cap's middle, against the body's

// A 4x4 matrix's inverse (GL order). False if it has none.
bool Invert(const float m[16], float out[16]) {
    double a[4][8];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 8; ++c) a[r][c] = c < 4 ? m[c * 4 + r] : double(c - 4 == r);
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        if (std::fabs(a[p][c]) < 1e-12) return false;
        for (int k = 0; k < 8; ++k) std::swap(a[c][k], a[p][k]);
        const double d = a[c][c];
        for (int k = 0; k < 8; ++k) a[c][k] /= d;
        for (int r = 0; r < 4; ++r)
            if (r != c) {
                const double f = a[r][c];
                for (int k = 0; k < 8; ++k) a[r][k] -= f * a[c][k];
            }
    }
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out[c * 4 + r] = float(a[r][c + 4]);
    return true;
}

class Gpu {
public:
    bool Init(const std::vector<uint64_t> &modifiers, int eyePx);
    int CoreSamples() const { return coreSamples_; }
    // vr false: an offscreen buffer to read back (--snapshot), no SteamVR
    bool MakeOutput(Output &o, bool vr = true);
    void FreeOutput(Output &o);
    // Draws the mesh (the capsules' hand) for both eyes into o and fences it; returns at once.
    // `tips`: the fingertips and their glow. `cut`: the model's wrist end (CutOf), capped.
    void Draw(Output &o, const handmesh::Mesh &m, const handmesh::Quad &q, const double eyes[2][3],
              const handstyle::Tips &tips, const Style &st);
    // ...or the model of that side, posed by `bones` (`p`: the hand's 21 points, for a glove look).
    void DrawModel(Output &o, bool right, const handskin::Bones &bones, const handmesh::Quad &q, const double eyes[2][3],
                   const handstyle::Tips &tips, const struct Cut &cut, const Style &st, const float p[21][3]);
    // ...or the camera hand: `m` (handmesh::Build) coloured from the cameras `use` (one or two).
    // (`grow`: how far past the tracked hand it's drawn, m)
    // `behind`: the panels it's drawn over and nowhere else (handbacking::Triangles), or null: all of it.
    // `seen`: where the square will be when it's seen (handglide.h): what's round the hand doesn't move with it.
    void DrawCamera(Output &o, const handmesh::Mesh &m, const handmesh::Quad &q, const double eyes[2][3], const handcamera::Use use[handcamera::kUses],
                    const handcamera::Params &p, const handmesh::Quad &seen, const std::vector<float> *behind = nullptr,
                    const handmesh::Reprojection *view = nullptr);
    // A grey camera texture of w x h, and rows y0..y1 of a frame into it; and the same for one
    // of two-byte pixels (a colour camera's Cb,Cr pairs: handcamerashader.h).
    GLuint CamTexture(int w, int h) { return CamTextureOf(GL_LUMINANCE, w, h); }
    GLuint CamTexture2(int w, int h) { return CamTextureOf(GL_LUMINANCE_ALPHA, w, h); }
    void Upload(GLuint tex, int w, int y0, int y1, const uint8_t *rows) { UploadOf(GL_LUMINANCE, tex, w, y0, y1, rows); }
    void Upload2(GLuint tex, int w, int y0, int y1, const uint8_t *rows) { UploadOf(GL_LUMINANCE_ALPHA, tex, w, y0, y1, rows); }
    // ...or the robot, posed by `bones`.
    void DrawRobot(Output &o, const handrobot::Bones &bones, const handmesh::Quad &q, const double eyes[2][3], const Style &st);
    bool Passed(Output &o);
    // What of the shared space is round the hands drawn from now on (null: nothing), and how far into
    // it, in metres, a hand goes before it's hidden.
    void Among(const handsolids::List *things, float slack, int64_t nowNs, const std::string &dir = handsolids::Dir()) {
        things_ = things, slack_ = slack;
        if (things_) painter_.Keep(*things_, nowNs, dir);
    }
    // Paint what the shared space's things cut out of a hand red instead (the "cut tint" command):
    // to see in the headset whether they hide it, and where.
    void Tint(bool on) { tint_ = on; }
    std::string SolidsStatus() const { return painter_.Status(); }
    // The output's pixels, RGBA, its first row the top (--snapshot).
    void Read(Output &o, std::vector<uint8_t> &rgba);
    void Done();

private:
    GLuint CamTextureOf(GLenum format, int w, int h);
    void UploadOf(GLenum format, GLuint tex, int w, int y0, int y1, const uint8_t *rows);
    void Body(GLuint prog, const handstyle::Tips &tips);
    void Eyes(const handmesh::Quad &q, const double eyes[2][3], GLuint prog, GLsizei count, const handmesh::Reprojection *view = nullptr);
    void Cap(const handmesh::Quad &q, const double eyes[2][3], const Cut &cut);
    // Which second pass: the models' and capsules' (Plain), the robot's, a glove look's, the camera hands'.
    enum class RimOf { Plain, Robot, Glove, Camera };
    void Rim(Output &o, const handmesh::Quad &q, const Style &st, RimOf of = RimOf::Plain, bool trace = false);
    void DrawHalves(GLuint prog);
    // Takes out of the hand in the scratch buffer what's behind one of the shared space's things. Its
    // depth there is of a surface `grow` m outside the tracked hand.
    void Hide(const handmesh::Quad &q, const double eyes[2][3], float grow = 0);
    // A glove look's own uniforms (handgloves::kGloveFs), glove_ in use.
    void Glove(const Style &st, bool right, const float p[21][3]);
    int eye_ = 0;
    vroutput::Maker maker_;   // the device, the display and SteamVR's layouts
    EGLContext ctx_ = EGL_NO_CONTEXT;
    handsolids::Painter painter_;
    handbacking::Mask backing_;
    const handsolids::List *things_ = nullptr;
    float slack_ = 0;
    bool tint_ = false;
    Output traced_;
    int coreSamples_ = 1;
    GLuint resolve_ = 0;
    GLuint body_ = 0, skin_ = 0, robot_ = 0, robotRim_ = 0, robotVbo_ = 0, robotIbo_ = 0, cap_ = 0, rim_ = 0, glove_ = 0, gloveRim_ = 0, camera_ = 0, cameraCore_ = 0, cameraDepth_ = 0, cameraRim_ = 0, scratchTex_ = 0, scratchDepth_ = 0, scratch_ = 0, coreTex_ = 0, core_ = 0, vbo_ = 0, ibo_ = 0, quad_ = 0;
    // A model's hands on the GPU, uploaded when first drawn and again when its data changes.
    struct ModelBuf {
        GLuint vbo[2] = {}, ibo[2] = {};
        unsigned generation = ~0u;
    };
    const ModelBuf &Uploaded(int model);
    std::vector<ModelBuf> models_;
};

bool Gpu::Init(const std::vector<uint64_t> &modifiers, int eyePx) {
    eye_ = eyePx;
    maker_.who = "handview", maker_.modifiers = modifiers;
    maker_.gbm = rendernode::Acquire("handview");
    if (!maker_.gbm) return false;
    maker_.egl = gpuctx::Load();
    if (!gpuctx::Open("handview", maker_.gbm, maker_.egl, gpuctx::kDestroyImage, &maker_.dpy, &ctx_)) return false;
    body_ = Program(kBodyVs, kBodyFs, {"pos", "nrm", "back"});
    skin_ = Program(kSkinVs, kBodyFs, {"pos", "nrm", "joints", "weights"});
    cap_ = Program(kCapVs, kCapFs, {"pos"});
    rim_ = Program(kRimVs, kRimFs, {"pos"});
    robot_ = Program(kRobotVs, kRobotFs, {"pos", "nrm", "info"});
    robotRim_ = Program(kRimVs, kRobotRimFs, {"pos"});
    glove_ = Program(kSkinVs, handgloves::kGloveFs, {"pos", "nrm", "joints", "weights"});
    gloveRim_ = Program(kRimVs, handgloves::kGloveRimFs, {"pos"});
    camera_ = Program(handcamera::kCameraVs, handcamera::kCameraFs, {"pos", "nrm", "back"});
    cameraCore_ = Program(handcamera::kCameraVs, handcamera::kCameraCoreFs, {"pos", "nrm", "back"});
    cameraDepth_ = Program(handcamera::kCameraDepthVs, kDepthFs, {"pos", "nrm"});
    resolve_ = Program(kRimVs, handcamera::kResolveFs, {"pos"});
    if (!resolve_ || !MakeOutput(traced_, false)) return false;
    glBindTexture(GL_TEXTURE_2D, traced_.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    cameraRim_ = Program(kRimVs, handcamera::kCameraRimFs, {"pos"});
    if (!body_ || !skin_ || !cap_ || !rim_ || !robot_ || !robotRim_ || !glove_ || !gloveRim_ || !camera_ || !cameraCore_ || !cameraDepth_ || !cameraRim_ || !backing_.Init(eye_))
        return false;
    painter_.Init();   // (without it nothing hides a hand)
    // the scratch buffer: both eyes side by side, with depth and stencil (the cap)
    glGenTextures(1, &scratchTex_);
    glBindTexture(GL_TEXTURE_2D, scratchTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2 * eye_, eye_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenRenderbuffers(1, &scratchDepth_);
    glBindRenderbuffer(GL_RENDERBUFFER, scratchDepth_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, 2 * eye_, eye_);
    glGenFramebuffers(1, &scratch_);
    glBindFramebuffer(GL_FRAMEBUFFER, scratch_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, scratchTex_, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, scratchDepth_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, scratchDepth_);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        return std::fprintf(stderr, "handview: scratch framebuffer incomplete\n"), false;
    // the camera hands' core (handcamerashader.h): the same size, read smoothly, no depth
    glGenTextures(1, &coreTex_);
    glBindTexture(GL_TEXTURE_2D, coreTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2 * eye_, eye_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &core_);
    glBindFramebuffer(GL_FRAMEBUFFER, core_);
    // Where the camera sees little contrast, the tracked silhouette sets
    // opacity. Resolve fractional coverage here so a moving quad can't
    // flip a whole column of pixels. Keep the camera shading single-sample.
    const char *ext = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
    if (ext && (" " + std::string(ext) + " ").find(" GL_EXT_multisampled_render_to_texture ") != std::string::npos) {
        auto attach = reinterpret_cast<PFNGLFRAMEBUFFERTEXTURE2DMULTISAMPLEEXTPROC>(
            eglGetProcAddress("glFramebufferTexture2DMultisampleEXT"));
        GLint samples = 0;
        glGetIntegerv(GL_MAX_SAMPLES_EXT, &samples);
        if (attach && samples >= 4) {
            attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, coreTex_, 0, 4);
            if (glGetError() == GL_NO_ERROR && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
                coreSamples_ = 4;
        }
    }
    if (coreSamples_ == 1)
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, coreTex_, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        return std::fprintf(stderr, "handview: core framebuffer incomplete\n"), false;
    glGenBuffers(1, &vbo_);
    glGenBuffers(1, &ibo_);
    const float quad[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glGenBuffers(1, &quad_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    // the robot: its vertices as they are (handrobot::Vertex), one mesh for both hands
    const handrobot::Mesh &r = handrobot::Model();
    glGenBuffers(1, &robotVbo_);
    glGenBuffers(1, &robotIbo_);
    glBindBuffer(GL_ARRAY_BUFFER, robotVbo_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(r.v.size() * sizeof(handrobot::Vertex)), r.v.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, robotIbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(r.idx.size() * sizeof(uint16_t)), r.idx.data(), GL_STATIC_DRAW);
    return true;
}

bool Gpu::MakeOutput(Output &o, bool vr) {
    const int w = 2 * eye_, h = eye_;
    if (!vr) {
        glGenTextures(1, &o.tex);
        glBindTexture(GL_TEXTURE_2D, o.tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &o.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, o.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, o.tex, 0);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    return vroutput::Make(maker_, w, h, o);
}

void Gpu::FreeOutput(Output &o) {
    if (o.tex) glDeleteTextures(1, &o.tex);
    vroutput::Free(maker_, o);
    o = Output{};
}

// The body pass's start: the scratch buffer cleared, depth on, `prog` in use.
void Gpu::Body(GLuint prog, const handstyle::Tips &tips) {
    glBindFramebuffer(GL_FRAMEBUFFER, scratch_);
    glViewport(0, 0, 2 * eye_, eye_);
    glClearColor(0, 0, 0, 0);
    glClearDepthf(1);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CW);   // the eye matrices put the top in the first row: counterclockwise turns clockwise
    glUseProgram(prog);
    glUniform3fv(glGetUniformLocation(prog, "tips"), 5, tips.at);
    glUniform1fv(glGetUniformLocation(prog, "tipw"), 5, tips.weight);
    glUniform1f(glGetUniformLocation(prog, "reach"), tips.reach);
}

// Both eyes' halves of the body: `count` indices of what's bound.
void Gpu::Eyes(const handmesh::Quad &q, const double eyes[2][3], GLuint prog, GLsizei count, const handmesh::Reprojection *view) {
    for (int e = 0; e < 2; ++e) {
        float mvp[16], physical[16];
        handmesh::EyeMatrix(q, eyes[e], 0.05, q.distance + 1.0, mvp, view ? &view->map[e] : nullptr);
        glViewport(e * eye_, 0, eye_, eye_);
        glUniformMatrix4fv(glGetUniformLocation(prog, "mvp"), 1, GL_FALSE, mvp);
        // Shown where Room View shows it, hidden by the shared space's things at its real depth
        // (handcamerashader.h's FT_PHYSICAL_DEPTH; the body's shader hasn't those uniforms).
        if (view) handmesh::EyeMatrix(q, eyes[e], 0.05, q.distance + 1.0, physical);
        glUniformMatrix4fv(glGetUniformLocation(prog, "depthMvp"), 1, GL_FALSE, view ? physical : mvp);
        glUniform1f(glGetUniformLocation(prog, "physical"), view ? 1.f : 0.f);
        // The shell samples back along the ray that produced this pixel.
        const double *origin = view ? view->camera[e] : eyes[e];
        glUniform3f(glGetUniformLocation(prog, "eye"), float(origin[0]), float(origin[1]), float(origin[2]));
        glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, nullptr);
    }
}

void Gpu::Draw(Output &o, const handmesh::Mesh &m, const handmesh::Quad &q, const double eyes[2][3],
               const handstyle::Tips &tips, const Style &st) {
    Body(body_, tips);
    glUniform2f(glGetUniformLocation(body_, "fade"), -0.01f, 0.10f);   // gone by handmesh.h kStub
    glUniform1f(glGetUniformLocation(body_, "open"), 0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(m.v.size() * sizeof(handmesh::Vertex)), m.v.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(m.idx.size() * sizeof(uint16_t)), m.idx.data(), GL_STREAM_DRAW);
    const GLsizei stride = sizeof(handmesh::Vertex);
    glEnableVertexAttribArray(0), glEnableVertexAttribArray(1), glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(handmesh::Vertex, p)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(handmesh::Vertex, n)));
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(handmesh::Vertex, back)));
    Eyes(q, eyes, body_, GLsizei(m.idx.size()));
    glDisableVertexAttribArray(1), glDisableVertexAttribArray(2);
    Hide(q, eyes);
    Rim(o, q, st);
}

// The model's buffers: positions, normals, joints, weights one after another, and the triangles.
const Gpu::ModelBuf &Gpu::Uploaded(int model) {
    if (size_t(model) >= models_.size()) models_.resize(size_t(model) + 1);
    ModelBuf &b = models_[size_t(model)];
    if (b.generation == handmodels::Generation(model)) return b;
    if (!b.vbo[0]) glGenBuffers(2, b.vbo), glGenBuffers(2, b.ibo);
    for (int side = 0; side < 2; ++side) {
        const handasset::Hand &a = handmodels::Hand(model, side);
        const size_t n = size_t(a.verts), sizes[4] = {n * 6, n * 3, n * 4, n * 4};
        glBindBuffer(GL_ARRAY_BUFFER, b.vbo[side]);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sizes[0] + sizes[1] + sizes[2] + sizes[3]), nullptr, GL_STATIC_DRAW);
        const void *parts[4] = {a.pos, a.nrm, a.joints, a.weights};
        size_t at = 0;
        for (int k = 0; k < 4; ++k) glBufferSubData(GL_ARRAY_BUFFER, GLintptr(at), GLsizeiptr(sizes[k]), parts[k]), at += sizes[k];
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b.ibo[side]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(a.tris * 3 * sizeof(uint16_t)), a.idx, GL_STATIC_DRAW);
    }
    b.generation = handmodels::Generation(model);
    return b;
}

void Gpu::DrawModel(Output &o, bool right, const handskin::Bones &bones, const handmesh::Quad &q, const double eyes[2][3],
                    const handstyle::Tips &tips, const Cut &cut, const Style &st, const float p[21][3]) {
    // a glove look: its own body shader (handgloves.h), the wrist end left open
    const bool glove = st.glove >= 0;
    const GLuint prog = glove ? glove_ : skin_;
    Body(prog, tips);
    // the model's wrist: its heel fades out toward the tracked wrist, and the short cuff past it
    // isn't drawn (seen end on, with the hand pointing away, it would hide the hand)
    glUniform2f(glGetUniformLocation(prog, "fade"), kModelFade[0], kModelFade[1]);
    glUniform1f(glGetUniformLocation(prog, "open"), 1);
    glUniform4fv(glGetUniformLocation(prog, "bones"), 3 * handskin::kJoints, &bones.m[0][0]);
    glUniform1f(glGetUniformLocation(prog, "posStep"), handasset::kPosStep);
    glUniform3fv(glGetUniformLocation(prog, "wrist"), 1, bones.wrist);
    glUniform3fv(glGetUniformLocation(prog, "fwd"), 1, bones.fwd);
    if (glove) Glove(st, right, p);
    const handasset::Hand &a = handmodels::Hand(bones.model, right);
    const size_t n = size_t(a.verts);
    const ModelBuf &buf = Uploaded(bones.model);
    glBindBuffer(GL_ARRAY_BUFFER, buf.vbo[right]);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf.ibo[right]);
    for (int k = 0; k < 4; ++k) glEnableVertexAttribArray(k);
    glVertexAttribPointer(0, 3, GL_SHORT, GL_FALSE, 0, nullptr);
    glVertexAttribPointer(1, 3, GL_BYTE, GL_TRUE, 0, reinterpret_cast<void *>(n * 6));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, 0, reinterpret_cast<void *>(n * 9));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, reinterpret_cast<void *>(n * 13));
    const GLsizei count = GLsizei(a.tris * 3);
    if (cut.ok && !glove) {
        // the cap's count first, on its own: every fragment drawn counts, in front or behind (with
        // the depth test on, the GPU may drop hidden ones before the stencil sees them), front
        // faces up, back faces down
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_ALWAYS, 0, 0xff);
        glStencilOpSeparate(GL_FRONT, GL_KEEP, GL_KEEP, GL_INCR_WRAP);
        glStencilOpSeparate(GL_BACK, GL_KEEP, GL_KEEP, GL_DECR_WRAP);
        glDisable(GL_DEPTH_TEST);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        Eyes(q, eyes, skin_, count);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
    }
    Eyes(q, eyes, prog, count);
    for (int k = 1; k < 4; ++k) glDisableVertexAttribArray(k);
    if (cut.ok && !glove) glEnable(GL_STENCIL_TEST), Cap(q, eyes, cut);
    glDisable(GL_STENCIL_TEST);
    Hide(q, eyes);
    Rim(o, q, st, glove ? RimOf::Glove : RimOf::Plain);
}

void Gpu::Glove(const Style &st, bool right, const float p[21][3]) {
    const handgloves::Frame f = handgloves::FrameOf(p, right);
    glUniform3fv(glGetUniformLocation(glove_, "hwrist"), 1, f.wrist);
    glUniform3fv(glGetUniformLocation(glove_, "halong"), 1, f.along);
    glUniform3fv(glGetUniformLocation(glove_, "hacross"), 1, f.across);
    glUniform3fv(glGetUniformLocation(glove_, "hback"), 1, f.back);
    static const auto start = std::chrono::steady_clock::now();
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    glUniform1f(glGetUniformLocation(glove_, "time"), float(std::fmod(t, 600.0)));
    glUniform1f(glGetUniformLocation(glove_, "glove"), float(st.glove));
    glUniform1f(glGetUniformLocation(glove_, "charge"), handgloves::Charge(p));
}

GLuint Gpu::CamTextureOf(GLenum format, int w, int h) {
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, format, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

void Gpu::UploadOf(GLenum format, GLuint tex, int w, int y0, int y1, const uint8_t *rows) {
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, w, y1 - y0, format, GL_UNSIGNED_BYTE, rows);
}

void Gpu::DrawCamera(Output &o, const handmesh::Mesh &m, const handmesh::Quad &q, const double eyes[2][3], const handcamera::Use use[handcamera::kUses],
                     const handcamera::Params &p, const handmesh::Quad &seen, const std::vector<float> *behind,
                     const handmesh::Reprojection *view) {
    const GLsizei stride = sizeof(handmesh::Vertex);
    auto mesh = [&] {
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(m.v.size() * sizeof(handmesh::Vertex)), m.v.data(), GL_STREAM_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(m.idx.size() * sizeof(uint16_t)), m.idx.data(), GL_STREAM_DRAW);
        glEnableVertexAttribArray(0), glEnableVertexAttribArray(1), glEnableVertexAttribArray(2);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(handmesh::Vertex, p)));
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(handmesh::Vertex, n)));
        glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(handmesh::Vertex, back)));
    };
    // the hand's solid middle first, into the core buffer's green: where the key never cuts
    const bool solid = p.key && p.solid >= 0;
    if (solid) {
        mesh();
        glBindFramebuffer(GL_FRAMEBUFFER, core_);
        glViewport(0, 0, 2 * eye_, eye_);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE);
        glUseProgram(cameraCore_);
        glUniform2f(glGetUniformLocation(cameraCore_, "fade"), p.wrist[0], p.wrist[1]);
        glUniform1f(glGetUniformLocation(cameraCore_, "grow"), p.tight ? -p.solid : p.margin);
        Eyes(q, eyes, cameraCore_, GLsizei(m.idx.size()), view);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    Body(camera_, handstyle::Tips{});
    const handcamera::Use &a = use[0], &b = use[1].ok ? use[1] : use[0];
    auto U = [&](const char *n) { return glGetUniformLocation(camera_, n); };
    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_2D, coreTex_);
    glUniform1i(U("solid"), 6);
    glUniform3f(U("solidp"), 1.f / float(2 * eye_), 1.f / float(eye_), solid ? (p.tight ? 1.f : 2.f) : 0.f);
    // colour cameras' frames: their Cb,Cr planes too, made RGB as the look says, and shown as they are
    const bool colour = a.colour && b.colour;
    float range[3], k[4];
    handcamera::YuvToRgb(p, range, k);
    range[2] *= a.vivid;   // fading in from grey
    // ...keyed by the tracking cameras' frames (handcamera::kUses), when there are any
    const handcamera::Use &ia = use[2], &ib = use[3].ok ? use[3] : use[2];
    const bool irKey = colour && ia.ok;
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, irKey ? ib.tex : a.tex);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, irKey ? ia.tex : a.tex);
    glUniform1i(U("irA"), 4);
    glUniform1i(U("irB"), 5);
    glUniformMatrix4fv(U("toIA"), 1, GL_FALSE, ia.to);
    glUniformMatrix4fv(U("toIB"), 1, GL_FALSE, ib.to);
    glUniform4fv(U("fIA"), 1, ia.f);
    glUniform4fv(U("fIB"), 1, ib.f);
    glUniform4fv(U("kIA"), 1, ia.k);
    glUniform4fv(U("kIB"), 1, ib.k);
    glUniform4f(U("sIA"), ia.s[0], ia.s[1], ia.s[2], ia.ok ? 1.f : 0.f);
    glUniform4f(U("sIB"), ib.s[0], ib.s[1], ib.s[2], use[3].ok ? 1.f : 0.f);
    glUniform4f(U("rowsI"), ia.rows[0], ia.rows[1], ib.rows[0], ib.rows[1]);
    glUniform2f(U("palmI"), ia.palm, ib.palm);
    glUniform2f(U("gainI"), ia.gain, ib.gain);
    glUniform3fv(U("tintI"), 1, p.tint);
    glUniform1f(U("spreadI"), p.keySpread);
    glUniform4fv(U("edgeA"), 1, a.edge.line.data());
    glUniform4fv(U("edgeB"), 1, b.edge.line.data());
    glUniform4f(U("edgeSupport"), a.edge.arm, b.edge.arm, a.edge.luma, b.edge.luma);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, colour ? b.tex2 : b.tex);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, colour ? a.tex2 : a.tex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, b.tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, a.tex);
    glUniform1i(U("camA"), 0);
    glUniform1i(U("camB"), 1);
    glUniform1i(U("uvA"), 2);
    glUniform1i(U("uvB"), 3);
    glUniform4f(U("yuv"), colour ? 1.f : 0.f, range[0], range[1], range[2]);
    glUniform4fv(U("yuvk"), 1, k);
    glUniformMatrix4fv(U("toA"), 1, GL_FALSE, a.to);
    glUniformMatrix4fv(U("toB"), 1, GL_FALSE, b.to);
    glUniform4fv(U("fA"), 1, a.f);
    glUniform4fv(U("fB"), 1, b.f);
    glUniform4fv(U("kA"), 1, a.k);
    glUniform4fv(U("kB"), 1, b.k);
    glUniform4f(U("sA"), a.s[0], a.s[1], a.s[2], a.ok ? 1.f : 0.f);
    glUniform4f(U("sB"), b.s[0], b.s[1], b.s[2], use[1].ok ? 1.f : 0.f);
    glUniform4f(U("rows"), a.rows[0], a.rows[1], b.rows[0], b.rows[1]);
    glUniform3f(U("look"), a.gain, b.gain, p.key && (!colour || irKey) ? 1.f : 0.f);
    glUniform4f(U("keyp"), p.keyLo, p.keyHi, a.palm, b.palm);
    glUniform2f(U("fade"), p.wrist[0], p.wrist[1]);
    const bool resolve = handcamera::Resolve(p) && (!colour || irKey);
    glUniform1f(U("armLight"), resolve ? (colour ? ia.armLight : a.armLight) : 0.f);
    const float reach = resolve ? handcamera::Reach(p) : handcamera::Grow(p);
    glUniform1f(U("grow"), reach);
    if (!solid) mesh();
    Eyes(q, eyes, camera_, GLsizei(m.idx.size()), view);
    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_2D, 0);   // the core pass below draws into it
    glActiveTexture(GL_TEXTURE0);
    if (things_) {
        // the hand's depth again, true at the wrist too (kCameraVs puts what fades out there far back)
        glClear(GL_DEPTH_BUFFER_BIT);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glUseProgram(cameraDepth_);
        glUniform1f(glGetUniformLocation(cameraDepth_, "grow"), reach);
        Eyes(q, eyes, cameraDepth_, GLsizei(m.idx.size()), view);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDisableVertexAttribArray(1), glDisableVertexAttribArray(2);   // (the things have only places)
        Hide(seen, eyes, reach);
        mesh();
    }
    // the core, into its own buffer: where the picture is whole, for the rim pass to fade it out from
    const float pxPerM = float(eye_ * q.nearer / std::max(q.size, 1e-3));
    const float core = handcamera::Core(p), soft = (handcamera::Grow(p) - core) * pxPerM;   // texels
    if (soft >= 0.5f) {
        glBindFramebuffer(GL_FRAMEBUFFER, core_);
        glViewport(0, 0, 2 * eye_, eye_);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(cameraCore_);
        glUniform2f(glGetUniformLocation(cameraCore_, "fade"), p.wrist[0], p.wrist[1]);
        glUniform1f(glGetUniformLocation(cameraCore_, "grow"), core);
        glDisable(GL_DEPTH_TEST);
        Eyes(q, eyes, cameraCore_, GLsizei(m.idx.size()), view);
    }
    glDisableVertexAttribArray(1), glDisableVertexAttribArray(2);
    if (behind) backing_.Draw(seen, eyes, *behind, painter_, things_);
    if (resolve) {
        glUseProgram(resolve_);
        glUniform1f(glGetUniformLocation(resolve_, "colourEdge"), colour ? 1.f : 0.f);
        glUniform1f(glGetUniformLocation(resolve_, "backed"), behind ? 1.f : 0.f);
        glUniform1i(glGetUniformLocation(resolve_, "backing"), 2);
        // A missing fragment can be intentional in a shared space.
        glUniform1f(glGetUniformLocation(resolve_, "repair"), !things_ && soft >= .5f ? 1.f : 0.f);
        glUniform1i(glGetUniformLocation(resolve_, "interior"), 3);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, coreTex_);
    }
    glUseProgram(cameraRim_);
    glUniform1f(glGetUniformLocation(cameraRim_, "colourEdge"), colour ? 1.f : 0.f);
    glUniform1f(glGetUniformLocation(cameraRim_, "backed"), behind ? 1.f : 0.f);
    glUniform1i(glGetUniformLocation(cameraRim_, "backing"), 2);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, backing_.tex());
    const float asItIs[3] = {1, 1, 1};
    glUniform3fv(glGetUniformLocation(cameraRim_, "hue"), 1, colour ? asItIs : p.tint);
    glUniform1f(glGetUniformLocation(cameraRim_, "soft"), soft);
    glUniform1f(glGetUniformLocation(cameraRim_, "probe"), resolve && p.tight ? .006f * pxPerM : 0.f);
    glUniform1i(glGetUniformLocation(cameraRim_, "core"), 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, coreTex_);
    glActiveTexture(GL_TEXTURE0);
    // this pass reads the scratch buffer smoothly too: the picture's own taps fall between texels
    glBindTexture(GL_TEXTURE_2D, scratchTex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    Rim(o, q, handstyle::kStyles[0], RimOf::Camera, resolve);
    glBindTexture(GL_TEXTURE_2D, scratchTex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

void Gpu::DrawRobot(Output &o, const handrobot::Bones &bones, const handmesh::Quad &q, const double eyes[2][3], const Style &st) {
    Body(robot_, handstyle::Tips{});   // its shader has no fingertips
    glUniform4fv(glGetUniformLocation(robot_, "segs"), 4 * handrobot::kSegs, &bones.seg[0][0]);
    glBindBuffer(GL_ARRAY_BUFFER, robotVbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, robotIbo_);
    const GLsizei stride = sizeof(handrobot::Vertex);
    for (int k = 0; k < 3; ++k) glEnableVertexAttribArray(k);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(handrobot::Vertex, p)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(handrobot::Vertex, n)));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(handrobot::Vertex, seg)));
    Eyes(q, eyes, robot_, GLsizei(handrobot::Model().idx.size()));
    for (int k = 1; k < 3; ++k) glDisableVertexAttribArray(k);
    Hide(q, eyes);
    Rim(o, q, st, RimOf::Robot);
}

// The cap (kCapFs) over the body in the scratch buffer, where the stencil says the view went in
// through the cut.
void Gpu::Cap(const handmesh::Quad &q, const double eyes[2][3], const Cut &cut) {
    glDisable(GL_DEPTH_TEST);
    glStencilFunc(GL_EQUAL, 0xff, 0xff);   // -1: one more back face than front, so in through the cut
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glUseProgram(cap_);
    glUniform3fv(glGetUniformLocation(cap_, "centre"), 1, cut.centre);
    glUniform3fv(glGetUniformLocation(cap_, "axis"), 1, cut.axis);
    glUniform3fv(glGetUniformLocation(cap_, "u"), 1, cut.u);
    glUniform3fv(glGetUniformLocation(cap_, "v"), 1, cut.v);
    glBindBuffer(GL_ARRAY_BUFFER, quad_);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    for (int e = 0; e < 2; ++e) {
        float mvp[16], inv[16];
        handmesh::EyeMatrix(q, eyes[e], 0.05, q.distance + 1.0, mvp);
        if (!Invert(mvp, inv)) continue;
        // how squarely the cut faces this eye: the rim pass's fresnel, as for the body
        double to[3], n = 0, facing = 0;
        for (int i = 0; i < 3; ++i) to[i] = eyes[e][i] - cut.centre[i], n += to[i] * to[i];
        for (int i = 0; i < 3; ++i) facing += to[i] * cut.axis[i] / std::sqrt(std::max(n, 1e-12));
        glViewport(e * eye_, 0, eye_, eye_);
        glUniformMatrix4fv(glGetUniformLocation(cap_, "inv"), 1, GL_FALSE, inv);
        glUniform2f(glGetUniformLocation(cap_, "look"), float(0.45 * std::fabs(facing)), kCapOpacity);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

void Gpu::Hide(const handmesh::Quad &q, const double eyes[2][3], float grow) {
    if (!things_) return;
    // only its alpha, by which the rim pass knows the hand: its colours stay, or they'd darken at the cut
    // (tinted: only its colour, red, as much as there's hand there, and the hand stays whole)
    if (tint_) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE), glEnable(GL_BLEND), glBlendFunc(GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA);
    else glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    painter_.Draw(*things_, {q, eyes, eye_, q.distance + 1.0}, handsolids::kSolid, grow - slack_, tint_ ? 1.f : 0.f, tint_);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_BLEND);
}

// The rim pass, from the scratch buffer into the output; fenced.
void Gpu::Rim(Output &o, const handmesh::Quad &q, const Style &st, RimOf of, bool trace) {
    const bool robot = of == RimOf::Robot;
    glDisable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, trace ? traced_.fbo : o.fbo);
    glViewport(0, 0, 2 * eye_, eye_);
    glClear(GL_COLOR_BUFFER_BIT);
    const GLuint prog = robot ? robotRim_ : of == RimOf::Glove ? gloveRim_ : of == RimOf::Camera ? cameraRim_ : rim_;
    glUseProgram(prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, scratchTex_);
    glUniform1i(glGetUniformLocation(prog, "tex"), 0);
    glUniform2f(glGetUniformLocation(prog, "texel"), 1.0f / (2 * eye_), 1.0f / eye_);
    glUniform1f(glGetUniformLocation(prog, "shade"), st.shade);
    glUniform1f(glGetUniformLocation(prog, "fres"), st.fres);
    glUniform1f(glGetUniformLocation(prog, "rimPow"), st.rimPow);
    glUniform3fv(glGetUniformLocation(prog, "glow"), 1, st.glow);
    if (robot) {
        glUniform3fv(glGetUniformLocation(prog, "shell"), 1, st.shell);
        glUniform3fv(glGetUniformLocation(prog, "dark"), 1, st.dark);
        glUniform3fv(glGetUniformLocation(prog, "accent"), 1, st.accent);
        glUniform4fv(glGetUniformLocation(prog, "opacity"), 1, st.opacity);
        glUniform2fv(glGetUniformLocation(prog, "shine"), 1, st.shine);
    } else {
        glUniform1f(glGetUniformLocation(prog, "body"), st.body);
        glUniform3fv(glGetUniformLocation(prog, "base"), 1, st.base);
        glUniform1f(glGetUniformLocation(prog, "tip"), st.tip);
        glUniform3fv(glGetUniformLocation(prog, "tint"), 1, st.tint);
        glUniform4fv(glGetUniformLocation(prog, "line"), 1, st.line);
        glUniform1f(glGetUniformLocation(prog, "lineW"), st.lineW * eye_ / 320.0f);
    }
    DrawHalves(prog);
    if (trace) {
        glBindFramebuffer(GL_FRAMEBUFFER, o.fbo);
        glUseProgram(resolve_);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, traced_.tex);
        glUniform1i(glGetUniformLocation(resolve_, "mask"), 1);
        glActiveTexture(GL_TEXTURE0);
        glUniform1i(glGetUniformLocation(resolve_, "source"), 0);
        glUniform2f(glGetUniformLocation(resolve_, "texel"), 1.f / (2 * eye_), 1.f / eye_);
        DrawHalves(resolve_);
    }
    vroutput::Fence(maker_, o);
    o.quad = q;
}

void Gpu::DrawHalves(GLuint prog) {
    glBindBuffer(GL_ARRAY_BUFFER, quad_);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    for (int e = 0; e < 2; ++e) {
        glViewport(e * eye_, 0, eye_, eye_);
        const float half = 0.5f / (2 * eye_);   // texel centres: the taps stay in this eye's half
        glUniform4f(glGetUniformLocation(prog, "box"), e * 0.5f + half, 0.5f / eye_, e * 0.5f + 0.5f - half, 1 - 0.5f / eye_);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

void Gpu::Read(Output &o, std::vector<uint8_t> &rgba) {
    glBindFramebuffer(GL_FRAMEBUFFER, o.fbo);
    rgba.resize(size_t(2 * eye_) * eye_ * 4);
    glReadPixels(0, 0, 2 * eye_, eye_, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
}

bool Gpu::Passed(Output &o) { return vroutput::Passed(maker_, o); }

void Gpu::Done() {
    FreeOutput(traced_);
    painter_.Done();
    backing_.Done();
    gpuctx::Close(maker_.dpy, ctx_);
    if (maker_.gbm) rendernode::Release();
}

// ------------------------------------------------------------------------------- the hands

// Each side's overlay and its three buffers: the one shown, the one shown before it (SteamVR
// may still be reading it), and one being drawn.
struct Side {
    const char *name;
    vr::VROverlayHandle_t overlay = vr::k_ulOverlayHandleInvalid;
    Output out[3];
    int shown = -1, before = -1, drawing = -1;
    bool visible = false;
    int64_t lastDraw = 0;
    uint64_t lastFrame = 0;
    double lastPalm[3] = {};
    float flash = 0;                   // the flash's pulse it was last drawn with
    const char *why = "not tracked";   // why it's hidden
    handhold::Side hold;               // between frames, a lost hand held, jumps refused (handhold.h)
    int stands = 0;                    // where the space's picture stood when it was drawn (handsolids.h)
    handfront::Steady front;           // how near it's brought in front of the space's planes, held steady
    handglide::Glide glide;            // a camera hand's picture moved along between frames (handglide.h)
    double glided[3] = {};             // ...by this much, as the overlay was last placed
    // since the last status line
    int draws = 0, busy = 0;
    double cpuMs = 0, worstMs = 0, meshMs = 0, gpuMs = 0, glideMm = 0;
    int glides = 0;
    int64_t drawnAt = 0;
    // the buffer being drawn: shown when up (the hand's still to be drawn), its tick, the camera frame it
    // comes from, and when it was drawn to be seen
    bool show = false;
    int64_t tickNs = 0, captureNs = 0, photonNs = 0;
};

// The pointer helper's word (see the top); older than 3 s it lapses.
struct Word {
    int side[2] = {0, 0};   // 0 off, 1 hand, 2 controller
    int64_t atNs = INT64_MIN / 2;
} g_word;

int WordSide(const char *s) { return !std::strcmp(s, "hand") ? 1 : !std::strcmp(s, "controller") ? 2 : 0; }

// Each side's hand controllers (not the pointer helper's own device), looked up once a second.
std::vector<vr::TrackedDeviceIndex_t> g_controllers[2];
int64_t g_controllersAt = INT64_MIN / 2;

// A controller of that side tracked within 15 cm of the palm.
bool ControllerAt(int side, const double palm[3], const vr::TrackedDevicePose_t *poses, int64_t now) {
    if (now - g_controllersAt >= 1'000'000'000) {
        g_controllersAt = now;
        g_controllers[0].clear(), g_controllers[1].clear();
        for (vr::TrackedDeviceIndex_t i = 1; i < vr::k_unMaxTrackedDeviceCount; ++i) {
            if (vr::VRSystem()->GetTrackedDeviceClass(i) != vr::TrackedDeviceClass_Controller) continue;
            const auto role = vr::VRSystem()->GetControllerRoleForTrackedDeviceIndex(i);
            if (role != vr::TrackedControllerRole_LeftHand && role != vr::TrackedControllerRole_RightHand) continue;
            char type[64] = "", model[64] = "";
            vr::VRSystem()->GetStringTrackedDeviceProperty(i, vr::Prop_ControllerType_String, type, sizeof type);
            vr::VRSystem()->GetStringTrackedDeviceProperty(i, vr::Prop_ModelNumber_String, model, sizeof model);
            if (!ftdev::IsHeld(type, model)) continue;   // our 3D mouse, or a bare hand's (conf/vrdevices.h)
            g_controllers[role == vr::TrackedControllerRole_RightHand].push_back(i);
        }
    }
    for (vr::TrackedDeviceIndex_t i : g_controllers[side]) {
        const auto &p = poses[i];
        if (!p.bPoseIsValid || p.eTrackingResult != vr::TrackingResult_Running_OK) continue;
        const auto &m = p.mDeviceToAbsoluteTracking.m;
        const double dx = m[0][3] - palm[0], dy = m[1][3] - palm[1], dz = m[2][3] - palm[2];
        if (dx * dx + dy * dy + dz * dz < 0.15 * 0.15) return true;
    }
    return false;
}

// --demo: a hand opening and closing, fingers up and the palm toward you, 45 cm ahead of `head`,
// 25 cm down and 12 cm to its side, turning slowly about its arm.
handcut::Hand DemoHand(const Mat &head, bool right, double t) {
    const double yaw = std::atan2(head.m[0][2], head.m[2][2]);   // the head's heading, level
    const double fx = -std::sin(yaw), fz = -std::cos(yaw), rx = std::cos(yaw), rz = -std::sin(yaw);
    const double side = right ? 1 : -1, turn = 0.5 * std::sin(t * 0.8);
    const double at[3] = {head.m[0][3] + 0.45 * fx + 0.12 * side * rx, head.m[1][3] - 0.33, head.m[2][3] + 0.45 * fz + 0.12 * side * rz};
    // the palm toward you, turned by `turn` about the vertical
    const double palm[3] = {-fx * std::cos(turn) + rx * std::sin(turn), 0, -fz * std::cos(turn) + rz * std::sin(turn)};
    const double up[3] = {0, 1, 0};
    handcut::Hand h;
    handskin::DemoPose("wave", right, at, palm, up, t, h);
    return h;
}

// The settings that pick how a hand is drawn (HANDS_VIEW_*), and the live commands' changes.
constexpr int kCapsules = -1, kRobot = -2, kCamera = -3;   // Look::model's that aren't handmodels'

struct Look {
    int model = 0;              // the 3D model (handmodels'), or kCapsules, kRobot, kCamera
    const Style *style = &handstyle::kStyles[0];
    bool inRoom = true;         // draw with Room View on too
    double girth = 1.25;        // the models' bones this much thicker than a real hand of the tracked one's build
};

// HANDS_VIEW_GIRTH, the girth command: 0.7-1.6
bool ParseGirth(const char *s, double &girth) {
    char *end = nullptr;
    const double g = std::strtod(s, &end);
    if (end == s || *end || !(g >= 0.7 && g <= 1.6)) return false;
    girth = g;
    return true;
}

// The person's own models, read again (handmodels::Scan): what it refused goes to the log.
void ScanModels() {
    std::string log;
    handmodels::Scan(handmodels::Folder(), log);
    if (!log.empty()) std::fprintf(stderr, "handview: %s\n", log.c_str());
}

// A model's name (HANDS_VIEW_MODEL, the model command): one of handmodels', robot, capsules or camera.
bool ParseModel(const char *name, int &model) {
    const int k = !std::strcmp(name, "capsules") ? kCapsules : !std::strcmp(name, "robot") ? kRobot
                : !std::strcmp(name, "camera") ? kCamera : handmodels::Find(name);
    if (k == -1 && std::strcmp(name, "capsules")) return false;
    model = k;
    return true;
}

std::string ModelNames() {
    std::string s;
    for (int k = 0; k < handmodels::Count(); ++k) s += std::string(handmodels::Name(k)) + "|";
    return s + "robot|capsules|camera";
}

const char *ModelName(int model) {
    return model == kRobot ? "robot" : model == kCamera ? "camera" : model < 0 ? "capsules" : handmodels::Name(model);
}

Look ReadLook(std::string &log) {
    Look k;
    ScanModels();
    // the drawn default (avatar/hand_models.py's DEFAULT too), for a setting naming no model; with no
    // setting at all, your real hands
    constexpr const char *kDefaultModel = "ultraleap";
    ParseModel(kDefaultModel, k.model);
    const std::string m = handcut::Setting("HANDS_VIEW_MODEL", "camera"), st = handcut::Setting("HANDS_VIEW_STYLE", "quest"),
                      r = handcut::Setting("HANDS_VIEW_ROOMVIEW", "1"), g = handcut::Setting("HANDS_VIEW_GIRTH", "");
    if (!ParseModel(m.c_str(), k.model)) log += "HANDS_VIEW_MODEL=" + m + " (ignored: " + ModelNames() + ") ";
    if (const Style *f = handstyle::Find(st.c_str())) k.style = f;
    else log += "HANDS_VIEW_STYLE=" + st + " (ignored: " + handstyle::Names() + ") ";
    if (r == "0" || r == "1") k.inRoom = r == "1";
    else log += "HANDS_VIEW_ROOMVIEW=" + r + " (ignored: 1|0) ";
    if (!g.empty() && !ParseGirth(g.c_str(), k.girth)) log += "HANDS_VIEW_GIRTH=" + g + " (ignored: 0.7-1.6) ";
    return k;
}

// How a hand is drawn, the CPU's part: pose it (a model, the robot) or build its mesh (the
// capsules), and place its square. False if there's nothing to draw. `mesh` holds the capsules'
// mesh, or the model's or the robot's posed points (its bounds).
bool Prepare(const Look &look, const handcut::Hand &h, const double headPos[3], const double eyes[2][3],
             handmesh::Mesh &mesh, handskin::Bones &bones, handrobot::Bones &robot, handmesh::Quad &q) {
    if (look.model == kRobot) {
        if (!handrobot::Pose(h, robot)) return false;
        handrobot::Points(robot, 4, mesh);
        return handmesh::Place(mesh, eyes, 0.05, q);
    }
    if (look.model >= 0) {
        if (!handskin::Pose(look.model, h, bones, handskin::Fullness(look.model, h.right) * look.girth)) return false;
        handskin::Points(h.right, bones, 3, mesh);   // a third of the vertices: the square has a margin
        return handmesh::Place(mesh, eyes, 0.05, q);
    }
    handmesh::Build(h, headPos, mesh);
    return handmesh::Place(mesh, eyes, 0.04, q);
}

struct V {
    double x, y, z;
    V(double a = 0, double b = 0, double c = 0) : x(a), y(b), z(c) {}
    V operator+(const V &o) const { return {x + o.x, y + o.y, z + o.z}; }
    V operator-(const V &o) const { return {x - o.x, y - o.y, z - o.z}; }
    V operator*(double k) const { return {x * k, y * k, z * k}; }
    double dot(const V &o) const { return x * o.x + y * o.y + z * o.z; }
    V cross(const V &o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
    V unit() const {
        const double n = std::sqrt(dot(*this));
        return n > 1e-12 ? *this * (1 / n) : V{};
    }
};

// The model's cut (the cap): from its skinned points (Prepare's), those within 5 mm of the cut:
// their middle, and the ellipse with their spread across the hand (points evenly round an
// ellipse spread by half its radius squared along each axis).
Cut CutOf(const handmesh::Mesh &points, const handskin::Bones &b) {
    Cut c;
    const V f(b.fwd[0], b.fwd[1], b.fwd[2]), w(b.wrist[0], b.wrist[1], b.wrist[2]);
    std::vector<V> near;
    for (const handmesh::Vertex &p : points.v) {
        const V q(p.p[0], p.p[1], p.p[2]);
        const double k = (w - q).dot(f);
        if (std::fabs(k - kModelFade[0]) <= 0.005) near.push_back(q);
    }
    if (near.size() < 6) return c;
    V m;
    for (const V &q : near) m = m + q;
    m = m * (1.0 / near.size());
    m = m + f * ((w - m).dot(f) - kModelFade[0]);   // onto the cut's plane
    // a square pair across the hand, and the spread along them
    const V a = (std::fabs(f.x) < 0.9 ? V(1, 0, 0) : V(0, 1, 0)).cross(f).unit(), bb = f.cross(a);
    double saa = 0, sab = 0, sbb = 0;
    for (const V &q : near) {
        const double x = (q - m).dot(a), y = (q - m).dot(bb);
        saa += x * x, sab += x * y, sbb += y * y;
    }
    saa /= near.size(), sab /= near.size(), sbb /= near.size();
    // its principal axes (a 2x2 symmetric matrix's eigenvectors)
    const double th = 0.5 * std::atan2(2 * sab, saa - sbb), cs = std::cos(th), sn = std::sin(th);
    const V e1 = a * cs + bb * sn, e2 = bb * cs - a * sn;
    const double l1 = saa * cs * cs + 2 * sab * cs * sn + sbb * sn * sn, l2 = saa * sn * sn - 2 * sab * cs * sn + sbb * cs * cs;
    const double r1 = std::sqrt(std::max(2 * l1, 1e-6)), r2 = std::sqrt(std::max(2 * l2, 1e-6));
    const V u = e1 * (1 / r1), v = e2 * (1 / r2);
    const double out[4][3] = {{m.x, m.y, m.z}, {f.x, f.y, f.z}, {u.x, u.y, u.z}, {v.x, v.y, v.z}};
    for (int i = 0; i < 3; ++i) c.centre[i] = float(out[0][i]), c.axis[i] = float(out[1][i]), c.u[i] = float(out[2][i]), c.v[i] = float(out[3][i]);
    c.ok = true;
    return c;
}

// flash: how far into the cyan a pulse (the flash command) is, 0..1, at `ago` seconds after it began.
constexpr double kFlashS = 0.5;
float FlashAmount(double ago) { return ago < 0 || ago > kFlashS ? 0.0f : float(std::sin(M_PI * ago / kFlashS)); }

// The look with a flash's pulse in it: the colours toward cyan, the accents brighter.
Style Flashed(const Style &st, float f) {
    Style o = st;
    const float cyan[3] = {0.30f, 0.88f, 1.0f};
    for (int i = 0; i < 3; ++i) {
        o.base[i] += (cyan[i] - o.base[i]) * 0.7f * f;
        o.glow[i] += (cyan[i] - o.glow[i]) * f;
        o.shell[i] += (cyan[i] - o.shell[i]) * 0.5f * f;
        o.accent[i] += (1.0f - o.accent[i]) * 0.6f * f;
        o.tint[i] += (cyan[i] - o.tint[i]) * f;
        o.line[i] += (cyan[i] - o.line[i]) * f;
    }
    o.body += (1.0f - o.body) * 0.5f * f, o.fres += (1.0f - o.fres) * 0.5f * f, o.tip += (1.0f - o.tip) * f;
    for (float &op : o.opacity) op += (1.0f - op) * 0.5f * f;
    return o;
}

// (The camera hands are drawn by the main loop, from the cameras; --snapshot draws them from a made-up
// picture (DrawDemoCamera), and --thumb, without one, as the capsules.)
void Render(Gpu &gpu, Output &o, const Look &look, const handcut::Hand &h, const handmesh::Mesh &mesh,
            const handskin::Bones &bones, const handrobot::Bones &robot, const handmesh::Quad &q, const double eyes[2][3]) {
    if (look.model == kRobot) return gpu.DrawRobot(o, robot, q, eyes, *look.style);
    const handstyle::Tips tips = handstyle::TipsFor(*look.style, h.p);
    if (look.model >= 0) gpu.DrawModel(o, h.right, bones, q, eyes, tips, CutOf(mesh, bones), *look.style, h.p);
    else gpu.Draw(o, mesh, q, eyes, tips, *look.style);
}

// The camera hands' look from the settings: HANDS_VIEW_CAMERA_GROW and HANDS_VIEW_CAMERA_SOFT in
// millimetres and HANDS_VIEW_CAMERA_BRIGHT (0.05 to 1), as the camera command takes them, and
// HANDS_VIEW_COLOR (0: never from the colour cameras; else from them while they run).
handcamera::Params ReadCameraLook() {
    handcamera::Params p;
    p.tight = handcut::Setting("HANDS_VIEW_CAMERA_TIGHT", "1") != "0";
    p.arm = handcut::Setting("HANDS_VIEW_CAMERA_ARM", "1") != "0";
    p.colour = handcut::Setting("HANDS_VIEW_COLOR", "1") != "0";
    p.room = handcut::Setting("HANDS_VIEW_CAMERA_ROOM", "0") == "1";
    p.glide = handcut::Setting("HANDS_VIEW_CAMERA_GLIDE", "1") != "0";
    const std::pair<const char *, const char *> keys[] = {{"HANDS_VIEW_CAMERA_MARGIN", "margin"}, {"HANDS_VIEW_CAMERA_GROW", "grow"}, {"HANDS_VIEW_CAMERA_SOFT", "soft"},
                                                               {"HANDS_VIEW_CAMERA_BRIGHT", "bright"}};
    for (const auto &[name, word] : keys) {
        const std::string v = handcut::Setting(name, "");
        if (!v.empty() && !handcamera::Command((std::string(word) + " " + v).c_str(), p))
            std::fprintf(stderr, "handview: %s=%s (ignored: a number)\n", name, v.c_str());
    }
    return p;
}

// --snapshot's camera hand: the surface as the main loop draws it, its picture the made-up one.
bool DrawDemoCamera(Gpu &gpu, Output &o, const handcamera::Demo &cam, const handcamera::Params &p, const handcut::Hand &h,
                    const double head[3], const double eyes[2][3], handmesh::Mesh &mesh, const std::vector<float> *behind = nullptr) {
    handmesh::Quad q;
    Mat pose{};
    for (int i = 0; i < 3; ++i) pose.m[i][i] = 1, pose.m[i][3] = float(head[i]);
    handcamera::Params look = p;
    const auto surface = handcamera::WithArm(h, pose, look);
    const handcamera::Fit demoFit;
    handmesh::Build(surface, head, mesh, surface.hasElbow ? look.wrist[1] : 0, &demoFit.width);
    handmesh::RoundHulls(mesh);
    if (!handmesh::Place(mesh, eyes, 0.04, q, handcamera::Reach(p))) return false;
    gpu.DrawCamera(o, mesh, q, eyes, cam.use, look, q, behind);
    return true;
}

// --snapshot: demo poses of both hands drawn offscreen into a PNG, then the cost of drawing.
int Snapshot(const char *path, int res, double seconds, const Look &look, bool colour, bool solid, bool backed) {
    Gpu gpu;
    if (!gpu.Init({}, res)) return 1;
    const bool camera = look.model == kCamera;
    handsolids::Demo box;
    handsolids::List boxes;
    const std::vector<float> none;   // (no panels)
    if ((solid || backed) && !box.Make()) return std::fprintf(stderr, "snapshot: no room in /tmp\n"), 1;
    const handcamera::Params camLook = ReadCameraLook();
    handcamera::Demo cam;
    if (camera) cam.Make(gpu, colour);
    Output out;
    if (!gpu.MakeOutput(out, false)) return std::fprintf(stderr, "snapshot: no offscreen buffer\n"), 1;
    const double eyes[2][3] = {{-0.032, 0, 0}, {0.032, 0, 0}}, head[3] = {0, 0, 0};
    struct Shot {
        const char *pose;
        double palm[3], up[3];
    };
    // the head at the origin looking along -z; each hand 40 cm ahead, 15 cm down, 10 cm aside
    const Shot shots[] = {{"open", {0, 0.3, 1}, {0, 1, -0.3}},    {"open", {0, -0.3, -1}, {0, 1, -0.3}},  // palm toward you, away
                          {"open", {0, 1, 0}, {0, 0, -1}},         {"fist", {0.5, 0, 1}, {0, 1, -0.3}},
                          {"point", {0, -1, 0.2}, {0, 0.2, -1}},   {"pinch", {1, 0, 0.6}, {0, 1, -0.4}},
                          {"spread", {0, 0.2, 1}, {0, 1, -0.2}}};
    const int rows = int(sizeof shots / sizeof shots[0]), W = 4 * res, H = rows * res;
    std::vector<uint8_t> img(size_t(W) * H * 3), px;
    handmesh::Mesh mesh;
    handskin::Bones bones;
    handrobot::Bones robot;
    for (int r = 0; r < rows; ++r)
        for (int right = 0; right < 2; ++right) {
            const Shot &sh = shots[r];
            const double side = right ? 1 : -1;
            // the left hand mirrored across the middle: its palm and fingers' sideways parts flip
            const double at[3] = {0.10 * side, -0.22, -0.40}, palm[3] = {sh.palm[0] * -side, sh.palm[1], sh.palm[2]},
                         up[3] = {sh.up[0] * -side, sh.up[1], sh.up[2]};
            handcut::Hand h;
            handmesh::Quad q;
            if (!handskin::DemoPose(sh.pose, right, at, palm, up, 0, h)) continue;
            if (solid || backed) {
                double middle[3];
                h.Palm(middle);
                box.At(middle, &boxes, backed ? 2 : 1);
                gpu.Among(&boxes, kSlackM, 0, box.dir);
            }
            if (camera) {
                if (!DrawDemoCamera(gpu, out, cam, camLook, h, head, eyes, mesh, backed ? &none : nullptr)) continue;
            } else {
                if (!Prepare(look, h, head, eyes, mesh, bones, robot, q)) continue;
                Render(gpu, out, look, h, mesh, bones, robot, q, eyes);
            }
            glFinish();
            gpu.Read(out, px);
            // over dark (the left hand) or light (the right): the rows' top first
            const float bg = right ? 0.62f : 0.12f;
            for (int y = 0; y < res; ++y)
                for (int x = 0; x < 2 * res; ++x) {
                    const uint8_t *c = &px[(size_t(y) * 2 * res + x) * 4];
                    uint8_t *d = &img[(size_t(r * res + y) * W + right * 2 * res + x) * 3];
                    const float a = c[3] / 255.0f;
                    for (int k = 0; k < 3; ++k) d[k] = uint8_t(std::lround(c[k] * a + 255 * bg * (1 - a)));
                }
        }
    if (!stbi_write_png(path, W, H, 3, img.data(), W * 3)) return std::fprintf(stderr, "snapshot: can't write %s\n", path), 1;
    std::printf("wrote %s: %d poses (open palm toward you, palm away, palm up, fist, point, pinch, spread), "
                "each row the left hand (left eye | right eye, over dark) and the right (over light); %s, %s\n",
                path, rows, ModelName(look.model), look.style->name);
    // the cost: both waving hands, each drawn 30 times a second, as ft-handview draws them
    const double cpu0 = CpuSeconds();
    double drawMs = 0, poseMs = 0, gpuMs = 0;
    int draws = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int frame = 0; std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < seconds; ++frame) {
        const auto tick = std::chrono::steady_clock::now();
        Mat ident{};
        ident.m[0][0] = ident.m[1][1] = ident.m[2][2] = 1;
        for (int right = 0; right < 2; ++right) {
            const auto t0 = std::chrono::steady_clock::now();
            const handcut::Hand h = DemoHand(ident, right, frame / 30.0);
            handmesh::Quad q;
            if (camera) {
                if (!DrawDemoCamera(gpu, out, cam, camLook, h, head, eyes, mesh)) continue;
            } else {
                if (!Prepare(look, h, head, eyes, mesh, bones, robot, q)) continue;
                poseMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                Render(gpu, out, look, h, mesh, bones, robot, q, eyes);
            }
            drawMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            ++draws;
        }
        const auto f0 = std::chrono::steady_clock::now();
        glFinish();   // as the fence would have passed by the next frame
        gpuMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - f0).count();
        std::this_thread::sleep_until(tick + std::chrono::microseconds(33333));
    }
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("%d draws in %.1f s: CPU %.3f ms per draw (posing and placing %.3f), %.1f%% of a core in all; "
                "then waiting for the GPU %.3f ms per draw\n", draws, wall, draws ? drawMs / draws : 0.0, draws ? poseMs / draws : 0.0,
                100 * (CpuSeconds() - cpu0) / wall, draws ? gpuMs / draws : 0.0);
    gpu.FreeOutput(out);
    gpu.Done();
    return 0;
}

// --thumb: one hand of the model drawn offscreen into a PNG, as the left eye sees it.
int Thumbnail(const char *path, int res, const Look &look) {
    Gpu gpu;
    if (!gpu.Init({}, res)) return 1;
    Output out;
    if (!gpu.MakeOutput(out, false)) return std::fprintf(stderr, "thumb: no offscreen buffer\n"), 1;
    const double eyes[2][3] = {{-0.032, 0, 0}, {0.032, 0, 0}}, head[3] = {0, 0, 0};
    const double at[3] = {0, -0.10, -0.40}, palm[3] = {0, -0.3, -1}, up[3] = {0, 1, -0.3};
    handcut::Hand h;
    handmesh::Quad q;
    handmesh::Mesh mesh;
    handskin::Bones bones;
    handrobot::Bones robot;
    if (!handskin::DemoPose("open", true, at, palm, up, 0, h) || !Prepare(look, h, head, eyes, mesh, bones, robot, q))
        return std::fprintf(stderr, "thumb: the hand can't be drawn\n"), 1;
    Render(gpu, out, look, h, mesh, bones, robot, q, eyes);
    glFinish();
    std::vector<uint8_t> px, img(size_t(res) * res * 4);
    gpu.Read(out, px);
    for (int y = 0; y < res; ++y) std::memcpy(&img[size_t(y) * res * 4], &px[size_t(y) * 2 * res * 4], size_t(res) * 4);
    gpu.FreeOutput(out);
    gpu.Done();
    if (!stbi_write_png(path, res, res, 4, img.data(), res * 4)) return std::fprintf(stderr, "thumb: can't write %s\n", path), 1;
    return 0;
}

// --models: every model's name and where it comes from.
int ListModels() {
    for (int k = 0; k < handmodels::Count(); ++k) std::printf("%s\t%s\n", handmodels::Name(k), handmodels::Generation(k) ? "own" : "bundled");
    std::printf("robot\tbuilt\ncapsules\tbuilt\ncamera\tbuilt\n");
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    double statusS = 0, seconds = 0;
    int res = 0;
    bool recordFit = false, demo = false, models = false, demoColour = false, demoSolid = false, demoBacked = false;
    const char *snapshot = nullptr, *thumb = nullptr;
    for (int i = 1; i < argc; ++i) {
        const bool more = i + 1 < argc;
        if (!std::strcmp(argv[i], "--status") && more) statusS = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--res") && more) res = std::clamp(std::atoi(argv[++i]), 64, 1024);
        else if (!std::strcmp(argv[i], "--seconds") && more) seconds = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--demo")) demo = true;
        else if (!std::strcmp(argv[i], "--snapshot") && more) snapshot = argv[++i];
        else if (!std::strcmp(argv[i], "--thumb") && more) thumb = argv[++i];
        else if (!std::strcmp(argv[i], "--colour")) demoColour = true;
        else if (!std::strcmp(argv[i], "--solids")) demoSolid = true;
        else if (!std::strcmp(argv[i], "--backed")) demoBacked = true;
        else if (!std::strcmp(argv[i], "--record-fit")) recordFit = true;
        else if (!std::strcmp(argv[i], "--models")) models = true;
        else return std::fprintf(stderr, "usage: ft-handview [--status S] [--res PX] [--demo] [--seconds S]\n"
                                         "       ft-handview --snapshot FILE.png [--res PX] [--seconds S] [--colour] [--solids | --backed]\n"
                                         "       ft-handview --thumb FILE.png [--res PX]\n"
                                         "       ft-handview --record-fit\n"
                                         "       ft-handview --models\n"), 2;
    }
    signal(SIGINT, Stop);
    signal(SIGTERM, Stop);
    setvbuf(stdout, nullptr, _IOLBF, 0);
    if (recordFit) {
        if (argc != 2) return 2;
        umask(0077);
        // Keep both eyes of both hands within the 250 ms recording tick.
        // Use PNG Sub instead of trying all five lossless filters per row.
        stbi_write_force_png_filter = 1;
        stbi_write_png_compression_level = 2;
        return handcamera::RecordFit<Gpu, Output>(ReadCameraLook(), MonoNs, stbi_write_png, g_stop);
    }
    std::string lookLog;
    Look look = ReadLook(lookLog);
    if (!lookLog.empty()) std::fprintf(stderr, "%s\n", lookLog.c_str());
    if (models) return ListModels();
    if (!res) res = look.model == kCamera && !snapshot && !thumb && !demo ? handcamera::kCameraEyePx : 320;
    if (snapshot) return Snapshot(snapshot, res, seconds > 0 ? seconds : 5, look, demoColour, demoSolid, demoBacked);
    if (thumb) return Thumbnail(thumb, res, look);

    const int sock = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    {
        sockaddr_un addr;
        if (bind(sock, reinterpret_cast<sockaddr *>(&addr), ft_sock_addr(FT_SOCK_HANDVIEW, &addr)) != 0)
            return std::perror("bind @ft_handview (already running?)"), 1;
    }

    vr::EVRInitError err = vr::VRInitError_None;
    vr::VR_Init(&err, vr::VRApplication_Overlay);
    if (err != vr::VRInitError_None) return std::fprintf(stderr, "openvr: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription(err)), 1;
    if (!vr::VRIPCResourceManager()) return std::fprintf(stderr, "openvr: no IVRIPCResourceManagerClient\n"), 1;
    Gpu gpu;
    if (!gpu.Init(vroutput::Modifiers(), res)) return 1;

    Side sides[2] = {{"left"}, {"right"}};
    for (Side &s : sides) {
        const std::string key = std::string("frametop.handview.") + s.name;
        if (vr::VROverlay()->CreateOverlay(key.c_str(), (std::string("Hand (") + s.name + ")").c_str(), &s.overlay) !=
            vr::VROverlayError_None)
            return std::fprintf(stderr, "can't create overlay %s (already running?)\n", key.c_str()), 1;
        vr::VROverlay()->SetOverlayFlag(s.overlay, vr::VROverlayFlags_SideBySide_Parallel, true);
        vr::VROverlay()->SetOverlaySortOrder(s.overlay, 100);   // over the panels (5-21) and their controls
        for (Output &o : s.out)
            if (!gpu.MakeOutput(o)) return 1;
    }

    roomview::Detector room;
    // A VR game runs (the input relay's word, input/game_pause.py): nothing drawn, the game draws its own
    // hands (user, 2026-12-06: drawing over The Light Brigade hung the GPU until the game lost its device).
    const std::string inGamePath = std::string(getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "/run/user/" + std::to_string(getuid())) + "/frametop-hands/in-game";
    bool inGame = false;
    room.SetLog(true);
    roomview::Force force = roomview::Force::Auto;
    if (!roomview::ParseForce(handcut::Setting("HANDS_ROOMVIEW", "auto"), &force))
        std::fprintf(stderr, "HANDS_ROOMVIEW: auto, on or off; taking auto\n");
    room.SetForce(force);
    handcut::Hands hands;
    // between the tracking's frames and past them (handhold.h): HANDS_VIEW_SMOOTH=0 draws each frame as it
    // comes, and a hand only while it's tracked; HANDS_VIEW_HOLD seconds a lost hand stays (3)
    const bool smooth = handcut::Setting("HANDS_VIEW_SMOOTH", "1") != "0";
    handhold::Params holdK;
    holdK.holdS = std::clamp(std::atof(handcut::Setting("HANDS_VIEW_HOLD", "3").c_str()), 0.0, 30.0);
    handmesh::Mesh mesh;
    handskin::Bones bones;
    handrobot::Bones robot;
    handcamera::Feed camHands;
    camHands.params = ReadCameraLook();
    if (const std::string v = handcut::Setting("HANDS_VIEW_CAMERA_LENSFIT", "measure"); !lensfit::ParseMode(v, &camHands.lensFit.lenses.mode))
        std::fprintf(stderr, "handview: HANDS_VIEW_CAMERA_LENSFIT=%s (ignored: off, measure or apply)\n", v.c_str());
    handcamera::Calibration calibration;
    calibration.automatic = handcut::Setting("HANDS_VIEW_CAMERA_GUIDE", "1") != "0";
    handcamera::FitGuide guide;
    camHands.calibration = &calibration;
    bool worn = false;
    int64_t nextWear = 0;
    handbacking::Behind behind;   // ft-screens' panels: where a camera hand is drawn with Room View on
    handsolids::List solids;      // ...and what of the shared space is round the hands
    handbend::Bends bends;        // ...and how a model hand bends where it meets them
    bends.SetOn(handcut::Setting("HANDS_VIEW_BEND", "1") != "0");
    float slack = kSlackM;
    std::printf("ft-handview: %dx%d per eye per hand%s; %s, %s; Room View %s, %s with it on; camera mask %dx\n", res, res,
                demo ? ", demo hands" : "", ModelName(look.model), look.style->name,
                force == roomview::Force::Auto ? "detected" : roomview::Name(force), look.inRoom ? "drawn" : "not drawn", gpu.CoreSamples());

    bool scene = false, constructRoomView = true;
    int64_t nextScene = 0, nextSettings = 0;
    const int64_t start = MonoNs();
    int64_t lastStatus = start;
    double cpu0 = CpuSeconds();
    vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
    Mat demoHead{};
    bool haveDemoHead = false;
    std::string statusLine = "starting";
    int64_t flashAt = INT64_MIN / 2;   // the flash command's time
    // the head's poses for `poses` (see the top): 30 a second, 20 s
    struct HeadPose {
        int64_t ns;
        Mat m;
    };
    std::vector<HeadPose> headPoses;
    size_t headNext = 0;
    constexpr size_t kHeadPoses = 600;
    int64_t headAt = 0;
    // the displays' timing (handtiming.h): SteamVR's, its rate and time to photons read every 2 s; how long
    // a draw takes from its tick to its buffer being up (followed, with some slack); the way there, timed
    handtiming::Vsync vsync;
    int64_t displayAt = INT64_MIN / 2;
    handtiming::Ready ready;
    constexpr double kReadySlackS = 0.001;
    handtiming::Stages stages;
    uint64_t readFrame = 0;
    auto readVsync = [&](int64_t at) {
        if (at - displayAt >= 2'000'000'000) {
            displayAt = at;
            vr::ETrackedPropertyError e = vr::TrackedProp_Success;
            const float hz = vr::VRSystem()->GetFloatTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_DisplayFrequency_Float, &e);
            if (e == vr::TrackedProp_Success && hz >= 30 && hz <= 240) vsync.hz = hz;
            const float ph = vr::VRSystem()->GetFloatTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd,
                                                                           vr::Prop_SecondsFromVsyncToPhotons_Float, &e);
            if (e == vr::TrackedProp_Success && ph >= 0 && ph < 0.05) vsync.toPhotonsS = ph;
        }
        float since = 0;
        uint64_t count = 0;
        const bool haveVsync = vr::VRSystem()->GetTimeSinceLastVsync(&since, &count) && since >= 0 && since < 1;
        if (haveVsync) vsync.sinceS = since;
        return haveVsync;
    };
    // a finished buffer goes up, with the square it was drawn for (shown unless the hand went)
    // a side's overlay where its shown buffer goes; a camera hand's moved along to where the hand is a
    // steady time before the photons at PHOTON_NS (handglide.h)
    // a camera hand's square, moved along to these photons (`d`: by how much)
    // Not near the shared space's things: what they hide of the hand, and where it meets Room View
    // round them, is cut into the picture and would slide with it past things that stay put, then
    // snap back at the next camera frame (user, 2026-12-12: jitter at FrameSpace's Blocks table, gone
    // with `camera glide off`).
    bool amongThings = false;
    auto Glided = [&](handmesh::Quad q, const Side &s, int64_t captureNs, int64_t photonNs, double *d = nullptr) {
        double by[3] = {};
        if (captureNs > 0 && camHands.params.glide && !amongThings) s.glide.Shift(captureNs, photonNs, by);
        for (int i = 0; i < 3; ++i) q.pose.m[i][3] += float(by[i] * q.nearer);
        if (d) std::copy(by, by + 3, d);
        return q;
    };
    auto place = [&](Side &s, int64_t photonNs) {
        const Output &o = s.out[s.shown];
        double d[3] = {};
        const Mat pose = Glided(o.quad, s, o.captureNs, photonNs, d).pose;
        for (int i = 0; i < 3; ++i) s.glided[i] = d[i];
        vr::VROverlay()->SetOverlayTransformAbsolute(s.overlay, vr::TrackingUniverseStanding, &pose);
        if (o.captureNs > 0) s.glideMm += 1000 * std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), ++s.glides;
    };
    auto submit = [&](Side &s) {
        Output &o = s.out[s.drawing];
        vr::VROverlay()->SetOverlayWidthInMeters(s.overlay, float(o.quad.size));
        vr::Texture_t tex = {&o.handle, vr::TextureType_SharedTextureHandle, vr::ColorSpace_Gamma};
        vr::VROverlay()->SetOverlayTexture(s.overlay, &tex);
        s.before = s.shown, s.shown = s.drawing, s.drawing = -1;
        const int64_t up = MonoNs();
        const int64_t photon = readVsync(up) ? up + int64_t(handtiming::Photons(vsync, 0) * 1e9) : s.photonNs;
        place(s, photon);
        s.gpuMs += (up - s.drawnAt) / 1e6;
        if (!s.visible && s.show) vr::VROverlay()->ShowOverlay(s.overlay), s.visible = true;
        // how long the draws take is followed (up fast, down slowly) so they start in time; and when it's seen
        ready.Add((up - s.tickNs) / 1e9);
        stages.Up(s.captureNs, s.tickNs, up, s.photonNs, photon);
    };

    while (!g_stop && (seconds <= 0 || (MonoNs() - start) / 1e9 < seconds)) {
        const auto tick = std::chrono::steady_clock::now();
        const int64_t now = MonoNs();
        vr::VREvent_t ev;
        while (vr::VRSystem()->PollNextEvent(&ev, sizeof ev)) {
            if (ev.eventType == vr::VREvent_Quit) {
                vr::VRSystem()->AcknowledgeQuit_Exiting();
                g_stop = 1;
            }
            room.Event(ev.eventType);
        }
        // commands
        static char buf[std::max(handbacking::kMaxBytes, handsolids::kMaxBytes) + 1];
        sockaddr_un from{};
        socklen_t fromLen = sizeof from;
        ssize_t n;
        while ((n = recvfrom(sock, buf, sizeof buf - 1, 0, reinterpret_cast<sockaddr *>(&from), &fromLen)) > 0) {
            buf[n] = 0;
            if (handsolids::Is(buf, size_t(n))) {
                solids.Take(buf, size_t(n), now);
                fromLen = sizeof from;
                continue;
            }
            if (handpose::Is(buf, size_t(n))) {
                handpose::Head head;
                std::vector<handpose::Hand> list;
                if (handpose::Decode(buf, size_t(n), &head, &list)) bends.Take(list, now);
                fromLen = sizeof from;
                continue;
            }
            while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == ' ')) buf[--n] = 0;
            char l[16], r[16], word[16], name[handmodels::kMaxName + 1];
            int allowed;
            std::string reply;
            if (std::sscanf(buf, "hands %15s %15s %d", l, r, &allowed) == 3) {
                g_word.side[0] = WordSide(l), g_word.side[1] = WordSide(r), g_word.atNs = now;
            } else if (!std::strncmp(buf, "backing ", 8)) {
                behind.Take(buf, now / 1000000);
            } else if (std::sscanf(buf, "roomview %15s", word) == 1) {
                roomview::Force f;
                if (!roomview::ParseForce(word, &f)) reply = "error roomview auto|on|off";
                else {
                    room.SetForce(f);
                    room.Update(now, scene, constructRoomView);
                    reply = std::string("ok ") + (room.on() ? "on" : "off") + " (" + room.why() + ")";
                }
            } else if (std::sscanf(buf, "model %31s", name) == 1 && (ScanModels(), ParseModel(name, look.model))) {
                reply = "ok";
            } else if (!std::strcmp(buf, "models")) {
                ScanModels();
                reply = "ok " + ModelNames();
            } else if (const Style *st = std::sscanf(buf, "style %15s", word) == 1 ? handstyle::Find(word) : nullptr) {
                look.style = st, reply = "ok";
            } else if (std::sscanf(buf, "inroom %15s", word) == 1 && (!std::strcmp(word, "1") || !std::strcmp(word, "0"))) {
                look.inRoom = word[0] == '1', reply = "ok";
            } else if (std::sscanf(buf, "girth %15s", word) == 1) {
                reply = ParseGirth(word, look.girth) ? "ok" : "error girth 0.7-1.6";
            } else if (double mm = 0; std::sscanf(buf, "slack %lf", &mm) == 1 && std::fabs(mm) <= 50) {
                slack = float(mm / 1000), reply = "ok";
            } else if (std::sscanf(buf, "cut tint %15s", word) == 1 && (!std::strcmp(word, "on") || !std::strcmp(word, "off"))) {
                gpu.Tint(word[1] == 'n'), reply = "ok";
            } else if (std::sscanf(buf, "bend %15s", word) == 1 && (!std::strcmp(word, "on") || !std::strcmp(word, "off"))) {
                bends.SetOn(word[1] == 'n'), reply = "ok";
            } else if (!std::strcmp(buf, "state")) {
                reply = "ok " + statusLine;
            } else if (!std::strcmp(buf, "flash")) {
                flashAt = now;
                reply = std::string("ok ") + std::to_string(int(sides[0].visible) + int(sides[1].visible));
            } else if (!std::strcmp(buf, "camera fit start")) {
                calibration.Start(now, true);
                reply = "ok";
            } else if (!std::strcmp(buf, "camera fit skip")) {
                calibration.Stop();
                calibration.offered = true;
                reply = "ok";
            } else if (!std::strcmp(buf, "camera guide off") || !std::strcmp(buf, "camera guide on")) {
                calibration.automatic = !std::strcmp(buf, "camera guide on");
                if (!calibration.automatic) calibration.Stop();
                reply = "ok";
            } else if (!std::strncmp(buf, "camera lensfit ", 15)) {
                if (!camHands.LensCommand(buf + 15, reply)) reply = "error camera lensfit off|measure|apply|reset|state";
            } else if (!std::strncmp(buf, "camera ", 7)) {
                reply = camHands.SetLook(buf + 7)
                            ? "ok"
                            : "error camera tight on|off|margin <mm>|grow <mm>|soft <mm>|arm on|off|wrist <from mm> <to mm>|key <lo> <hi>|key off|key spread <px>|solid <mm>|solid off|gain <x>|gain auto|"
                              "bright <0-1>|tint <r> <g> <b>|colour on|off|yuv 601|709 full|tv|cgain <x>|lag <ms>|room on|off|match on|off|trace on|off";
            } else if (double secs = 0; std::sscanf(buf, "poses %lf", &secs) == 1) {
                reply = "ok";
                const int64_t since = now - int64_t(std::clamp(secs, 0.0, 20.0) * 1e9);
                for (size_t k = 0; k < headPoses.size(); ++k) {
                    const HeadPose &p = headPoses[(headNext + k) % headPoses.size()];
                    if (p.ns < since) continue;
                    char line[320];
                    int len = std::snprintf(line, sizeof line, "\n%lld", (long long)p.ns);
                    for (int r = 0; r < 3; ++r)
                        for (int c = 0; c < 4; ++c) len += std::snprintf(line + len, sizeof line - len, " %.5f", p.m.m[r][c]);
                    reply += line;
                }
            } else reply = "error hands <L> <R> <allowed>|roomview auto|on|off|models|model " + ModelNames() + "|style " + handstyle::Names() + "|inroom 1|0|girth 0.7-1.6|camera ...|slack <mm>|cut tint on|off|bend on|off|state|flash|poses <S>";
            if (reply == "ok")
                for (Side &s : sides) s.lastFrame = ~uint64_t(0);   // a new look shows at once
            if (!reply.empty() && fromLen > offsetof(sockaddr_un, sun_path))
                sendto(sock, reply.data(), reply.size(), 0, reinterpret_cast<sockaddr *>(&from), fromLen);
            fromLen = sizeof from;
        }
        // Room View
        if (now >= nextScene) {
            nextScene = now + 500'000'000, scene = vr::VRApplications()->GetCurrentSceneProcessId() != 0;
            inGame = access(inGamePath.c_str(), F_OK) == 0;
        }
        if (now >= nextSettings) {
            nextSettings = now + 5'000'000'000;
            vr::EVRSettingsError se;
            const bool v = vr::VRSettings()->GetBool("camera", "enableConstructRoomView", &se);
            constructRoomView = se == vr::VRSettingsError_None ? v : true;
        }
        const bool roomOn = room.Update(now, scene, constructRoomView);

        vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0, poses, vr::k_unMaxTrackedDeviceCount);
        const vr::TrackedDevicePose_t &hp = poses[vr::k_unTrackedDeviceIndex_Hmd];
        const Mat &head = hp.mDeviceToAbsoluteTracking;
        if (hp.bPoseIsValid && now - headAt >= 33'000'000) {
            headAt = now;
            if (headPoses.size() < kHeadPoses) headPoses.push_back({now, head});
            else headPoses[headNext] = {now, head}, headNext = (headNext + 1) % kHeadPoses;
        }
        const float flash = FlashAmount((now - flashAt) / 1e9);
        std::vector<handcut::Hand> shown;
        uint64_t frame = 0;
        if (demo) {
            if (!haveDemoHead && hp.bPoseIsValid) demoHead = head, haveDemoHead = true;
            if (haveDemoHead) {
                const double t = (now - start) / 1e9;
                shown = {DemoHand(demoHead, false, t), DemoHand(demoHead, true, t)};
                frame = uint64_t(t * 30);   // a "hands frame" 30 times a second
            }
        }
        // when what's drawn now reaches the eyes: the hands are moved ahead to then
        // Pair the display phase with the time it was read. A late submit
        // below can sample another phase while processing the first hand.
        const int64_t phaseAt = MonoNs();
        const bool timed = readVsync(phaseAt);
        const int64_t shownPhoton = timed ? phaseAt + int64_t(handtiming::Photons(vsync, 0) * 1e9) : 0;
        const double photonS = timed ? (phaseAt - now) * 1e-9 + handtiming::Photons(vsync, ready.s + kReadySlackS) : 0.025;
        hands.SetPrediction(true, photonS * 1000);
        // the camera hands: where the cameras saw them (their pictures are from then), not moved ahead
        const bool camera = look.model == kCamera && !demo;
        if (!demo && !inGame && hp.bPoseIsValid && (!roomOn || look.inRoom) && hands.Update(head, now)) {
            shown = camera ? hands.seen() : hands.shown();
            frame = hands.frame();
            if (frame != readFrame) readFrame = frame, stages.Read(hands.captureNs(), hands.publishNs(), now);
        }
        double eyes[2][3];
        if (hp.bPoseIsValid) handcut::EyePositions(head, eyes);
        const double headPos[3] = {head.m[0][3], head.m[1][3], head.m[2][3]};
        const bool heard = now - g_word.atNs < 3'000'000'000;
        const bool among = solids.fresh(now) && !solids.things().empty();
        gpu.Among(among ? &solids : nullptr, slack, now);
        amongThings = among;
        // the colour cameras' frames, while the camera hands show (or just did)
        camHands.Ask(now, camera, sides[0].show || sides[1].show);

        if (now >= nextWear) {
            nextWear = now + 250000000;
            const auto activity = vr::VRSystem()->GetTrackedDeviceActivityLevel(vr::k_unTrackedDeviceIndex_Hmd);
            worn = activity == vr::k_EDeviceActivityLevel_UserInteraction || activity == vr::k_EDeviceActivityLevel_UserInteraction_Timeout;
        }
        const bool canFit = camera && !inGame && hp.bPoseIsValid && ft_pin_allowed() && (!roomOn || look.inRoom)
                            && !(heard && (g_word.side[0] == 2 || g_word.side[1] == 2));
        calibration.Tick(now, worn, canFit, hands.captureNs(), hands.captureHead(), shown);
        guide.Update(now, calibration);

        for (int si = 0; si < 2; ++si) {
            Side &s = sides[si];
            const handcut::Hand *tracked = nullptr;
            for (const handcut::Hand &c : shown)
                if (c.right == bool(si)) tracked = &c;
            double palm[3] = {};
            if (tracked) tracked->Palm(palm);
            const char *why = nullptr;
            if (!ft_pin_allowed()) why = "Steam PIN locked";
            else if (!hp.bPoseIsValid) why = "no head pose";
            else if (inGame && !demo) why = "VR game";
            else if (roomOn && !demo && !look.inRoom) why = "Room View on";
            else if (demo) why = tracked ? nullptr : "not tracked";
            else if (heard ? g_word.side[si] == 2 : tracked && ControllerAt(si, palm, poses, now))
                why = heard ? "controller (helper)" : "controller near";
            // the pose to draw: the tracked one, blended in; a lost one held still a while
            const handcut::Hand *h = tracked;
            if (why || demo || !smooth || camera) s.hold.Reset();
            else h = s.hold.Update(tracked, frame, now, holdK);
            if (!why && !h) why = "not tracked";
            if (h && h != tracked) h->Palm(palm);
            s.show = !why;
            const bool submitted = s.drawing >= 0 && gpu.Passed(s.out[s.drawing]);
            if (submitted) submit(s);
            if (why) {
                s.why = why;
                if (s.visible) vr::VROverlay()->HideOverlay(s.overlay), s.visible = false;
                s.glide.Reset();
                continue;
            }
            s.why = s.hold.frozen() ? "held" : "shown";
            // a camera hand's picture moved along to this display frame's photons (handglide.h)
            // submit already placed a newly finished buffer at its own display time.
            if (!submitted && camera && camHands.params.glide && s.visible && s.shown >= 0 && s.out[s.shown].captureNs > 0 && timed)
                place(s, shownPhoton);
            // draw on a new hands frame, and every display frame while it moves (half a millimetre or more:
            // it's predicted on) or a frame blends in; a held hand stays as it was drawn
            const double moved = std::sqrt((palm[0] - s.lastPalm[0]) * (palm[0] - s.lastPalm[0]) +
                                           (palm[1] - s.lastPalm[1]) * (palm[1] - s.lastPalm[1]) +
                                           (palm[2] - s.lastPalm[2]) * (palm[2] - s.lastPalm[2]));
            // and through a flash, until it's drawn without it again
            const bool flashing = (flash > 0 || s.flash > 0) && now - s.lastDraw >= 20'000'000;
            const bool held = s.hold.frozen();
            const bool again = now - s.lastDraw >= 5'000'000;   // (not twice for one display frame)
            const bool want = (frame != s.lastFrame && !held) || (moved > 0.0005 && again) || (s.hold.blending(now) && again) ||
                              !s.visible || flashing || s.stands != solids.stands() || (bends.easing(si) && again);
            if (!want) continue;
            if (s.drawing >= 0) {   // the GPU is still on the last one
                s.busy += s.visible;
                continue;
            }
            const auto t0 = std::chrono::steady_clock::now();
            handmesh::Quad q;
            if (camera) {
                // a new camera frame's picture, for the surface where it was seen from the head then
                handcamera::Use use[handcamera::kUses];
                const Mat &capHead = hands.captureHead();
                const double capPos[3] = {capHead.m[0][3], capHead.m[1][3], capHead.m[2][3]};
                timespec raw;
                clock_gettime(CLOCK_MONOTONIC_RAW, &raw);
                const int64_t rawOff = int64_t(raw.tv_sec) * 1'000'000'000 + raw.tv_nsec - MonoNs();
                auto picture = camHands.params;
                const auto surface = handcamera::WithArm(*h, capHead, picture);
                if (!camHands.Ready(gpu, now) || !camHands.Take(gpu, si, surface, capHead, hands.captureNs(), rawOff, use)) {
                    s.why = camHands.why;
                    if (s.visible) vr::VROverlay()->HideOverlay(s.overlay), s.visible = false;
                    s.lastFrame = frame;
                    continue;
                }
                const handcamera::Fit base;
                const auto &fit = calibration.mismatch ? base : calibration.fit[si];
                const auto arm = camHands.Arm(surface, capHead, use);
                handmesh::Build(surface, capPos, mesh, surface.hasElbow ? picture.wrist[1] : 0, &fit.width, &arm);
                handmesh::RoundHulls(mesh);
                const bool overPanels = roomOn && !demo && !picture.room && behind.fresh(now / 1000000);
                // Matched to Room View near the shared space's things too: only the hand's depth, which
                // decides what they hide of it, is its physical one (handcamerashader.h). Switching the
                // match off near them made the hand jump smaller each time a thing came and went.
                handmesh::Reprojection projection;
                const bool match = overPanels && picture.matchRoom &&
                                   handcamera::RoomProjection(camHands.cams, head, eyes, projection);
                const auto *view = match ? &projection : nullptr;
                if (!handmesh::Place(mesh, eyes, 0.04, q, handcamera::Reach(picture), view)) continue;
                handfront::Apply(q, eyes, s.front.Next(handfront::Need(q, eyes, solids.planes(now)), now));
                s.meshMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                int pick = 0;
                while (pick == s.shown || pick == s.before) ++pick;
                s.tickNs = now, s.captureNs = hands.captureNs(), s.photonNs = now + int64_t(photonS * 1e9);
                s.glide.Frame(palm, s.captureNs, s.photonNs);
                // (it's seen for a display frame or two: the middle of them)
                const handmesh::Quad seen = Glided(q, s, s.captureNs, s.photonNs + int64_t(0.5e9 / vsync.hz));
                gpu.DrawCamera(s.out[pick], mesh, q, eyes, use, picture, seen, overPanels ? &behind.triangles() : nullptr, view);
                s.flash = 0;
                s.drawing = pick, s.drawnAt = MonoNs();
                s.out[pick].captureNs = s.captureNs;
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                ++s.draws, s.cpuMs += ms, s.worstMs = std::max(s.worstMs, ms);
                s.lastFrame = frame, s.lastDraw = now, s.stands = solids.stands();
                std::memcpy(s.lastPalm, palm, sizeof palm);
                continue;
            }
            // bent where it meets the shared space's things (handbend.h)
            handcut::Hand bent = *h;
            const bool bending = bends.Lay(si, bent.p, now);
            if (!Prepare(look, bending ? bent : *h, headPos, eyes, mesh, bones, robot, q)) continue;
            handfront::Apply(q, eyes, s.front.Next(handfront::Need(q, eyes, solids.planes(now)), now));
            s.meshMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            int pick = 0;
            while (pick == s.shown || pick == s.before) ++pick;
            if (flash > 0) {
                const Style st = Flashed(*look.style, flash);
                Look lit = look;
                lit.style = &st;
                Render(gpu, s.out[pick], lit, *h, mesh, bones, robot, q, eyes);
            } else {
                Render(gpu, s.out[pick], look, *h, mesh, bones, robot, q, eyes);
            }
            s.flash = flash;
            s.drawing = pick, s.drawnAt = MonoNs();
            s.tickNs = now, s.captureNs = demo || held ? 0 : hands.captureNs(), s.photonNs = now + int64_t(photonS * 1e9);
            s.out[pick].captureNs = 0;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            ++s.draws, s.cpuMs += ms, s.worstMs = std::max(s.worstMs, ms);
            s.lastFrame = frame, s.lastDraw = now, s.stands = solids.stands();
            std::memcpy(s.lastPalm, palm, sizeof palm);
        }

        if (now - lastStatus >= int64_t((statusS > 0 ? statusS : 2) * 1e9)) {
            const double dt = (now - lastStatus) / 1e9, cpu1 = CpuSeconds();
            char line[4096];   // room for the lens fit's pairs too
            int k = std::snprintf(line, sizeof line, "room view %s (%s%s), helper %s; %s, %s; CPU %.1f%%", roomOn ? "on" : "off",
                                  room.why(), roomOn && !look.inRoom ? ": not drawn" : "", heard ? "heard" : "silent",
                                  ModelName(look.model), look.style->name, 100 * (cpu1 - cpu0) / dt);
            for (Side &s : sides)
                k += std::snprintf(line + k, sizeof line - k, "; %s %s, %.1f draws/s, CPU %.2f ms avg (posing %.2f) %.2f worst, up after %.1f ms, %d busy, "
                                   "%d losses held, %d jumps held off",
                                   s.name, s.why, s.draws / dt, s.draws ? s.cpuMs / s.draws : 0.0,
                                   s.draws ? s.meshMs / s.draws : 0.0, s.worstMs,
                                   s.draws ? s.gpuMs / s.draws : 0.0, s.busy, s.hold.holds, s.hold.jumps);
            // whatever the look: whether the shared space's things can hide a hand (before 2026-12-14 this
            // showed only with camera hands, so model hands left with nothing hiding them said nothing)
            if (solids.fresh(now))
                k += std::snprintf(line + k, sizeof line - k, "; the shared space: %zu things round the hands, %zu planes, %d joints bent%s, %s%s",
                                   solids.things().size(), solids.planes(now).size(), bends.contacts(now), bends.on() ? "" : " (off)",
                                   gpu.SolidsStatus().c_str(),
                                   std::fabs(slack - kSlackM) > 1e-6f ? (", slack " + std::to_string(int(std::lround(slack * 1000))) + " mm").c_str() : "");
            if (look.model == kCamera)
                k += std::snprintf(line + k, sizeof line - k, "; camera hands: drawn %.0f mm past the hand, the last %.0f fading, "
                                   "%d frames without a picture, %d in colour (%s; grey beside them %d out of its picture, %d with no frame), %s", handcamera::Grow(camHands.params) * 1000,
                                   (handcamera::Grow(camHands.params) - handcamera::Core(camHands.params)) * 1000, camHands.missed, camHands.inColour,
                                   !camHands.params.colour ? "off" : camHands.HasColour() ? "the colour cameras run" : "no colour cameras", camHands.greyOut, camHands.greyLate,
                                   !roomOn ? "whole (Room View off)" : camHands.params.room ? "over the room too"
                                   : !behind.fresh(now / 1000000) ? "whole (no panels from ft-screens)"
                                   : ("only over " + std::to_string(behind.panels()) + " panels" +
                                      (among ? " and " + std::to_string(solids.things().size()) + " of the shared space's things" : "")).c_str());
            if (look.model == kCamera) {
                const int n = sides[0].glides + sides[1].glides;
                if (camHands.inColour)
                    k += std::snprintf(line + k, sizeof line - k, ", %d repeated colour frames, %d lens changes, %.1f ms mean absolute dequeue skew",
                                       camHands.repeats, camHands.lensChanges, camHands.sumSkewMs / camHands.inColour);
                if (camHands.inColour) k += std::snprintf(line + k, sizeof line - k, ", %s", camHands.lensFit.Line(camHands.cams).c_str());
                if (!camHands.params.glide) k += std::snprintf(line + k, sizeof line - k, ", not glided");
                else
                    k += std::snprintf(line + k, sizeof line - k, ", glided %.1f mm avg to %.0f ms after the cameras",
                                       n ? (sides[0].glideMm + sides[1].glideMm) / n : 0.0,
                                       1000 * std::max(sides[0].glide.lagS, sides[1].glide.lagS));
            }
            camHands.repeats = camHands.lensChanges = 0;
            camHands.sumSkewMs = 0;
            camHands.missed = camHands.inColour = camHands.greyOut = camHands.greyLate = 0;
            k += std::snprintf(line + k, sizeof line - k, "; %s", stages.Line().c_str());
            statusLine = line;
            if (statusS > 0) std::printf("%s\n", line);
            for (Side &s : sides)
                s.draws = s.busy = s.hold.holds = s.hold.jumps = s.glides = 0, s.cpuMs = s.worstMs = s.meshMs = s.gpuMs = s.glideMm = 0;
            lastStatus = now, cpu0 = cpu1;
        }
        // once a display frame while a hand shows, just in time for the next frame composed (handtiming.h),
        // meanwhile putting a buffer up as soon as it's drawn; else 20 times a second, and 10 with Room View
        // on (nothing to draw: a hand shows up a little later, for less waking)
        const bool busy = sides[0].visible || sides[1].visible || sides[0].drawing >= 0 || sides[1].drawing >= 0 || flash > 0;
        const bool idle = (roomOn && !look.inRoom || inGame) && !demo;
        const auto at = std::chrono::steady_clock::now();
        auto next = tick + std::chrono::microseconds(busy ? 11111 : idle ? 100000 : 50000);
        if (busy && readVsync(MonoNs()))
            next = at + std::chrono::microseconds(
                            int64_t(handtiming::Wake(vsync, ready.s + kReadySlackS + handtiming::kWakeEarlyS, 0.002) * 1e6));
        while (!g_stop && (sides[0].drawing >= 0 || sides[1].drawing >= 0) &&
               std::chrono::steady_clock::now() + std::chrono::microseconds(500) < next) {
            std::this_thread::sleep_for(std::chrono::microseconds(500));
            for (Side &s : sides)
                if (s.drawing >= 0 && gpu.Passed(s.out[s.drawing])) submit(s);
        }
        std::this_thread::sleep_until(next);
    }
    for (Side &s : sides) {
        vr::VROverlay()->DestroyOverlay(s.overlay);
        for (Output &o : s.out) gpu.FreeOutput(o);
    }
    guide.Done();
    gpu.Done();
    vr::VR_Shutdown();
    close(sock);
    return 0;
}
