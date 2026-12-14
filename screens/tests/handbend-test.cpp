// Offline tests for handbend.h and handpose.h: the shared space's bends laid on a drawn hand.
//
// Build and run: the justfile's test-c.
#include "../handbend.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace {

int g_fail = 0, g_checks = 0;
void Check(bool ok, int line, const char *what) {
    ++g_checks;
    if (!ok) ++g_fail, std::printf("handbend-test.cpp:%d: FAILED: %s\n", line, what);
}
#define CHECK(cond) Check((cond), __LINE__, #cond)

constexpr int64_t kMs = 1'000'000;

// A right hand, flat at y = 0, its fingers along -z.
void Flat(float p[21][3]) {
    for (int j = 0; j < 21; ++j) p[j][0] = j ? 0.02f * ((j - 1) / 4) - 0.04f : 0, p[j][1] = 0, p[j][2] = j ? -0.03f - 0.025f * ((j - 1) % 4) : 0;
}

// The index fingertip lifted 1 cm.
handpose::Hand Lift() {
    float p[21][3], bent[21][3];
    Flat(p), Flat(bent);
    bent[8][1] += 0.01f;
    handpose::Hand h;
    h.right = 1, h.contacts = 1;
    CHECK(handpose::Moves(p, bent, h));
    return h;
}

void TestEase() {
    handbend::Bends b;
    float p[21][3];
    Flat(p);
    CHECK(!b.Lay(1, p, 10 * kMs) && p[8][1] == 0 && b.contacts(10 * kMs) == 0);   // nothing heard
    b.Take({Lift()}, 20 * kMs);
    CHECK(b.contacts(20 * kMs) == 1);
    // eases in: some of it a tick on, all of it after a while, and the other hand not at all
    Flat(p);
    CHECK(b.Lay(1, p, 31 * kMs) && p[8][1] > 0.001f && p[8][1] < 0.009f && b.easing(1));
    float last = p[8][1];
    for (int64_t t = 42; t < 280; t += 11) {   // (heard till 150: fresh till 290)
        Flat(p);
        b.Lay(1, p, t * kMs);
        CHECK(p[8][1] >= last - 1e-6f);
        last = p[8][1];
        if (t < 150) b.Take({Lift()}, t * kMs);
    }
    CHECK(std::fabs(last - 0.01f) < 0.0003f && std::fabs(p[7][1]) < 1e-6f);
    float other[21][3];
    Flat(other);
    CHECK(!b.Lay(0, other, 300 * kMs) && other[8][1] == 0);
    // not heard again: eases out
    for (int64_t t = 300; t < 600; t += 11) Flat(p), b.Lay(1, p, t * kMs);
    CHECK(std::fabs(p[8][1]) < 1e-6f && !b.easing(1) && b.contacts(600 * kMs) == 0);
    // switched off: eases out too, though it's heard
    b.Take({Lift()}, 600 * kMs);
    for (int64_t t = 600; t < 800; t += 11) Flat(p), b.Lay(1, p, t * kMs), b.Take({Lift()}, t * kMs);
    CHECK(p[8][1] > 0.009f);
    b.SetOn(false);
    for (int64_t t = 800; t < 1000; t += 11) Flat(p), b.Lay(1, p, t * kMs), b.Take({Lift()}, t * kMs);
    CHECK(std::fabs(p[8][1]) < 1e-6f && !b.on());
}

// The bend goes with the hand: on one turned a quarter about y and moved, it lifts the same finger.
void TestFrame() {
    const handpose::Hand h = Lift();
    float p[21][3], t[21][3];
    Flat(p);
    for (int j = 0; j < 21; ++j) t[j][0] = p[j][2] + 0.3f, t[j][1] = p[j][1] + 1.2f, t[j][2] = -p[j][0];
    CHECK(handpose::Bend(h.d, 1, t));
    CHECK(std::fabs(t[8][1] - 1.21f) < 1e-5f && std::fabs(t[7][1] - 1.2f) < 1e-6f);
    float squashed[21][3] = {};
    CHECK(!handpose::Bend(h.d, 1, squashed));
}

void TestWire() {
    const std::string msg = handpose::Encode(3, 44, {Lift()});
    handpose::Head head;
    std::vector<handpose::Hand> out;
    CHECK(handpose::Is(msg.data(), msg.size()) && handpose::Decode(msg.data(), msg.size(), &head, &out) && head.ns == 44 && out.size() == 1);
    CHECK(!handpose::Decode(msg.data(), msg.size() + 1, &head, &out));
    handpose::Hand far = Lift();
    far.d[2][2] = 1;
    const std::string bad = handpose::Encode(3, 44, {far});
    CHECK(!handpose::Decode(bad.data(), bad.size(), &head, &out));
    CHECK(!handpose::Is("solids ", 8));
}

}  // namespace

int main() {
    TestEase();
    TestFrame();
    TestWire();
    std::printf("handbend-test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
