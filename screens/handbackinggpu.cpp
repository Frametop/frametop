// Where a camera hand is drawn (handbackinggpu.h).
#include "handbackinggpu.h"

#include <cstdio>
#include <initializer_list>

namespace handbacking {

namespace {

const char *kFlatVs = R"(
attribute vec3 pos;
uniform mat4 mvp;
void main() { gl_Position = mvp * vec4(pos, 1.0); })";
const char *kFlatFs = R"(
precision mediump float;
void main() { gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0); })";

const char *kSpreadVs = R"(
attribute vec2 pos;
uniform vec4 box;   // this eye's half, in texture coordinates: x0 y0 x1 y1
varying vec2 uv;
void main() {
    // Rasterization already lands on pixel centres. The inset box is
    // for clamping neighbouring samples, not scaling the whole image.
    uv = vec2(0.5 * (step(0.5, box.x) + pos.x), pos.y);
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
})";
// Each pixel as much as the nearest of what's drawn within `past`: whole as far as half of that,
// and less from there.
const char *kSpreadFs = R"(
precision highp float;
uniform sampler2D tex;
uniform vec4 box;
uniform vec2 past;
varying vec2 uv;
float at(vec2 d) { return texture2D(tex, clamp(uv + d * past, box.xy, box.zw)).a; }
void main() {
    float m = at(vec2(0.0));
    // The spread is a maximum. A fully covered pixel already has it.
    if (m >= 1.0) { gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0); return; }
    for (int r = 1; r <= 6; ++r) {
        float far = float(r) / 6.0, w = 1.0 - smoothstep(0.5, 1.0, far);
        for (int i = 0; i < 12; ++i) {
            float a = (float(i) + 0.5 * mod(float(r), 2.0)) * 0.5235988;
            m = max(m, w * at(vec2(cos(a), sin(a)) * far));
        }
    }
    gl_FragColor = vec4(0.0, 0.0, 0.0, m);
})";

GLuint Program(const char *vs, const char *fs) {
    const GLuint prog = glCreateProgram();
    for (const auto &part : {std::make_pair(GLenum(GL_VERTEX_SHADER), vs), std::make_pair(GLenum(GL_FRAGMENT_SHADER), fs)}) {
        const GLuint s = glCreateShader(part.first);
        glShaderSource(s, 1, &part.second, nullptr);
        glCompileShader(s);
        glAttachShader(prog, s);
        glDeleteShader(s);
    }
    glBindAttribLocation(prog, 0, "pos");
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (ok) return prog;
    char log[1024] = "";
    glGetProgramInfoLog(prog, sizeof log, nullptr, log);
    std::fprintf(stderr, "handview: what's behind a hand can't be drawn: %s\n", log);
    glDeleteProgram(prog);
    return 0;
}

}  // namespace

bool Mask::Init(int eyePx) {
    px_ = eyePx / 2;   // (it's all soft)
    flat_ = Program(kFlatVs, kFlatFs), spread_ = Program(kSpreadVs, kSpreadFs);
    if (!flat_ || !spread_) return false;
    glGenTextures(2, tex_);
    glGenFramebuffers(2, fbo_);
    for (int i = 0; i < 2; ++i) {
        glBindTexture(GL_TEXTURE_2D, tex_[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2 * px_, px_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_[i], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            return std::fprintf(stderr, "handview: the framebuffer for what's behind a hand is incomplete\n"), false;
    }
    glGenBuffers(1, &panels_);
    glGenBuffers(1, &square_);
    const float square[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glBindBuffer(GL_ARRAY_BUFFER, square_);
    glBufferData(GL_ARRAY_BUFFER, sizeof square, square, GL_STATIC_DRAW);
    return true;
}

void Mask::Done() {
    glDeleteProgram(flat_), glDeleteProgram(spread_);
    glDeleteTextures(2, tex_), glDeleteFramebuffers(2, fbo_);
    glDeleteBuffers(1, &panels_), glDeleteBuffers(1, &square_);
    *this = Mask();
}

void Mask::Draw(const handmesh::Quad &q, const double eyes[2][3], const std::vector<float> &panels, const handsolids::Painter &painter, const handsolids::List *things) {
    constexpr double kFarthest = 100;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glEnableVertexAttribArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_[0]);
    glViewport(0, 0, 2 * px_, px_);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!panels.empty()) {
        glUseProgram(flat_);
        glBindBuffer(GL_ARRAY_BUFFER, panels_);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(panels.size() * sizeof(float)), panels.data(), GL_STREAM_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
        for (int e = 0; e < 2; ++e) {
            float mvp[16];
            handmesh::EyeMatrix(q, eyes[e], 0.05, kFarthest, mvp);
            glViewport(e * px_, 0, px_, px_);
            glUniformMatrix4fv(glGetUniformLocation(flat_, "mvp"), 1, GL_FALSE, mvp);
            glDrawArrays(GL_TRIANGLES, 0, GLsizei(panels.size() / 3));
        }
    }
    if (things) painter.Draw(*things, {q, eyes, px_, kFarthest}, 0, 0, 1);
    // ...and past their edges
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_[1]);
    glUseProgram(spread_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_[0]);
    glUniform1i(glGetUniformLocation(spread_, "tex"), 0);
    const float past = q.size > 0 ? float(kPast * q.nearer / q.size) : 0;   // in parts of the square
    glUniform2f(glGetUniformLocation(spread_, "past"), past / 2, past);
    glBindBuffer(GL_ARRAY_BUFFER, square_);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    for (int e = 0; e < 2; ++e) {
        glViewport(e * px_, 0, px_, px_);
        const float half = 0.5f / float(2 * px_), low = 0.5f / float(px_);   // texel centres: the taps stay in this eye's half
        glUniform4f(glGetUniformLocation(spread_, "box"), float(e) * 0.5f + half, low, float(e) * 0.5f + 0.5f - half, 1 - low);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

}  // namespace handbacking
