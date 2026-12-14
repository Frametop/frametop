// The shared space's things on ft-handview's GPU (handsolidgpu.h).
#include "handsolidgpu.h"

#include <fcntl.h>
#include <sys/stat.h>

#include <algorithm>
#include <cstdio>

namespace handsolids {

namespace {

constexpr int64_t kKeepNs = 20'000'000'000;   // a mesh out of every list this long is let go
constexpr int kMostFetched = 24;              // files read in one go
constexpr int64_t kRetryNs = 1'000'000'000;   // a mesh whose file couldn't be read is tried again this often

const char *kVs = R"(
precision highp float;
attribute vec3 pos;
uniform mat4 world;
uniform mat4 scene;
uniform mat4 mvp;
uniform vec3 eye;
uniform float nearer;
varying vec3 at;
void main() {
    vec4 p = world * vec4(pos, 1.0);
    at = (scene * p).xyz;
    vec3 to = eye - p.xyz;
    p.xyz += to * (nearer / max(length(to), 0.02));   // along the eye's own line of sight: it covers what it did
    gl_Position = mvp * p;
})";
const char *kFs = R"(
precision highp float;
uniform vec3 lo;
uniform vec3 hi;
uniform vec4 colour;
varying vec3 at;
void main() {
    if (any(lessThan(at, lo)) || any(greaterThan(at, hi))) discard;
    gl_FragColor = colour;
})";

GLuint Compile(GLenum kind, const char *src) {
    const GLuint s = glCreateShader(kind);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    return s;
}

// GL's column-major 4x4 of a 3x4 by rows.
void Gl(const float m[12], float out[16]) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 3; ++r) out[c * 4 + r] = m[r * 4 + c];
        out[c * 4 + 3] = c == 3 ? 1.f : 0.f;
    }
}

// A file's bytes, none when it isn't the user's own plain one.
std::string Read(const std::string &path) {
    std::string out;
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return out;
    struct stat st;
    constexpr size_t most = 64 + kMostVertices * 12 + kMostIndices * 4;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == getuid() && size_t(st.st_size) <= most) {
        out.resize(size_t(st.st_size));
        size_t got = 0;
        for (ssize_t n; got < out.size() && (n = read(fd, &out[got], out.size() - got)) > 0;) got += size_t(n);
        out.resize(got);
    }
    close(fd);
    return out;
}

}  // namespace

bool Through(const Thing &t, const handmesh::Quad &q, const double eyes[2][3]) {
    for (int e = 0; e < 2; ++e) {
        double a[3], b[3], la = 0, lb = 0, d = 0;
        for (int k = 0; k < 3; ++k) {
            a[k] = q.pose.m[k][3] - eyes[e][k], b[k] = t.mid[k] - eyes[e][k];
            la += a[k] * a[k], lb += b[k] * b[k], d += a[k] * b[k];
        }
        la = std::sqrt(la), lb = std::sqrt(lb);
        if (lb <= t.radius || la < 1e-6) return true;
        const double apart = std::acos(std::clamp(d / (la * lb), -1.0, 1.0));
        if (apart <= std::atan(q.size * 0.7072 / la) + std::asin(t.radius / lb)) return true;
    }
    return false;
}

bool Painter::Init() {
    const char *ext = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
    if (!ext || !std::strstr(ext, "GL_OES_element_index_uint"))
        return std::fprintf(stderr, "handview: no GL_OES_element_index_uint: the shared space's things don't hide the hands\n"), false;
    const GLuint prog = glCreateProgram(), vs = Compile(GL_VERTEX_SHADER, kVs), fs = Compile(GL_FRAGMENT_SHADER, kFs);
    glAttachShader(prog, vs), glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "pos");
    glLinkProgram(prog);
    glDeleteShader(vs), glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetProgramInfoLog(prog, sizeof log, nullptr, log);
        std::fprintf(stderr, "handview: the shared space's things can't be drawn: %s\n", log);
        glDeleteProgram(prog);
        return false;
    }
    prog_ = prog;
    auto at = [&](const char *name) { return glGetUniformLocation(prog_, name); };
    uWorld_ = at("world"), uScene_ = at("scene"), uMvp_ = at("mvp"), uEye_ = at("eye"), uNearer_ = at("nearer");
    uLo_ = at("lo"), uHi_ = at("hi"), uColour_ = at("colour");
    return true;
}

void Painter::Drop(Held &h) {
    if (h.vbo) glDeleteBuffers(1, &h.vbo), glDeleteBuffers(1, &h.ibo);
    h = Held{};
}

void Painter::Done() {
    for (auto &h : held_) Drop(h.second);
    held_.clear();
    if (prog_) glDeleteProgram(prog_), prog_ = 0;
}

void Painter::Keep(const List &list, int64_t nowNs, const std::string &dir) {
    if (!prog_) return;
    if (list.session() != session_) {
        for (auto &h : held_) Drop(h.second);
        held_.clear(), session_ = list.session();
    }
    int fetched = 0;
    for (const Thing &t : list.things()) {
        auto it = held_.find(t.mesh);
        if (it == held_.end()) {
            if (fetched >= kMostFetched) continue;
            it = held_.emplace(t.mesh, Held{}).first;
            ++fetched, Fetch(it->second, t.mesh, dir, nowNs);
        } else if (!it->second.vbo && nowNs - it->second.triedNs >= kRetryNs && fetched < kMostFetched) {
            // (until 2026-12-14 a mesh read too soon, or half written, stayed unread while it was wanted)
            ++fetched, Fetch(it->second, t.mesh, dir, nowNs);
        }
        it->second.wantedNs = nowNs;
    }
    for (auto it = held_.begin(); it != held_.end();) {
        if (nowNs - it->second.wantedNs <= kKeepNs) { ++it; continue; }
        Drop(it->second);
        it = held_.erase(it);
    }
}

bool Painter::Fetch(Held &h, uint32_t mesh, const std::string &dir, int64_t nowNs) {
    h.triedNs = nowNs;
    Mesh m;
    if (!DecodeMesh(Read(dir + "/" + MeshName(session_, mesh)), &m) || m.idx.empty()) return ++failed_, false;
    glGenBuffers(1, &h.vbo), glGenBuffers(1, &h.ibo);
    glBindBuffer(GL_ARRAY_BUFFER, h.vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(m.pos.size() * 4), m.pos.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, h.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(m.idx.size() * 4), m.idx.data(), GL_STATIC_DRAW);
    h.indices = uint32_t(m.idx.size());
    return true;
}

std::string Painter::Status() const {
    size_t unread = 0;
    for (const auto &h : held_) unread += !h.second.vbo;
    char s[160];
    std::snprintf(s, sizeof s, "%zu meshes held, %zu unread, %llu failed reads, %d things drawn last", held_.size() - unread, unread,
                  static_cast<unsigned long long>(failed_), drawn_);
    return prog_ ? s : "no GPU for them";
}

void Painter::Draw(const List &list, const View &view, uint32_t flags, float nearer, float alpha, bool red) const {
    drawn_ = 0;
    if (!prog_) return;
    std::vector<const Thing *> seen;
    for (const Thing &t : list.things())
        if ((t.flags & flags) == flags && Through(t, view.quad, view.eyes)) seen.push_back(&t);
    if (seen.empty()) return;
    for (const Thing *t : seen) {
        const auto it = held_.find(t->mesh);
        drawn_ += it != held_.end() && it->second.vbo;
    }
    glUseProgram(prog_);
    glUniform1f(uNearer_, nearer), glUniform4f(uColour_, red ? 1.f : 0.f, 0, 0, alpha);
    glEnableVertexAttribArray(0);
    for (int e = 0; e < 2; ++e) {
        float mvp[16];
        handmesh::EyeMatrix(view.quad, view.eyes[e], 0.05, view.farthest, mvp);
        glViewport(e * view.px, 0, view.px, view.px);
        glUniformMatrix4fv(uMvp_, 1, GL_FALSE, mvp);
        glUniform3f(uEye_, float(view.eyes[e][0]), float(view.eyes[e][1]), float(view.eyes[e][2]));
        GLuint bound = 0;
        for (const Thing *t : seen) {
            const auto it = held_.find(t->mesh);
            if (it == held_.end() || !it->second.vbo || t->first > it->second.indices || t->count > it->second.indices - t->first) continue;
            if (bound != it->second.vbo) {
                bound = it->second.vbo;
                glBindBuffer(GL_ARRAY_BUFFER, bound);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, it->second.ibo);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
            }
            float m[16];
            Gl(t->world, m);
            glUniformMatrix4fv(uWorld_, 1, GL_FALSE, m);
            Gl(t->scene, m);
            glUniformMatrix4fv(uScene_, 1, GL_FALSE, m);
            const float all[3] = {1e30f, 1e30f, 1e30f}, none[3] = {-1e30f, -1e30f, -1e30f};
            glUniform3fv(uLo_, 1, t->flags & kCut ? t->lo : none);
            glUniform3fv(uHi_, 1, t->flags & kCut ? t->hi : all);
            glDrawElements(GL_TRIANGLES, GLsizei(t->count), GL_UNSIGNED_INT, reinterpret_cast<const void *>(uintptr_t(t->first) * 4));
        }
    }
}

}  // namespace handsolids
