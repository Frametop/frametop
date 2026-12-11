// Offline tests for handbacking.h: the panel list ft-screens sends ft-handview (its words, what's
// refused), the panels as triangles (flat and curved), and when a list is sent and kept.
//
// Build and run: the justfile's test-c.
#include "../handbacking.h"
#include "../handcontent.h"

#include <cmath>
#include <cstdio>

namespace {

int g_fail = 0, g_checks = 0;
void Check(bool ok, int line, const char *what) {
    ++g_checks;
    if (!ok) ++g_fail, std::printf("handbacking-test.cpp:%d: FAILED: %s\n", line, what);
}
#define CHECK(cond) Check((cond), __LINE__, #cond)
#define NEAR(a, b, tol) CHECK(std::fabs(double(a) - double(b)) <= (tol))

using handbacking::Surface;

// A panel at `at`, turned `yaw` about the room's up.
Surface Panel(float x, float y, float z, float yaw, float w, float h, float curve) {
    Surface s;
    const float c = std::cos(yaw), n = std::sin(yaw);
    const float m[3][4] = {{c, 0, n, x}, {0, 1, 0, y}, {-n, 0, c, z}};
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 4; ++k) s.pose.m[r][k] = m[r][k];
    s.width = w, s.height = h, s.curve = curve;
    return s;
}

void TestWords() {
    const std::vector<Surface> list = {Panel(0.1f, 1.2f, -1.5f, 0.3f, 1.6f, 0.9f, 0), Panel(-1, 1, -1, -0.7f, 2.4f, 1.0f, 1.8f)};
    const std::string msg = handbacking::Encode(list);
    CHECK(msg.rfind("backing 2 ", 0) == 0);
    std::vector<Surface> got;
    CHECK(handbacking::Decode(msg.c_str(), &got));
    CHECK(got.size() == 2);
    for (size_t i = 0; i < got.size() && i < list.size(); ++i) {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) NEAR(got[i].pose.m[r][c], list[i].pose.m[r][c], 1e-4);
        NEAR(got[i].width, list[i].width, 1e-4), NEAR(got[i].height, list[i].height, 1e-4), NEAR(got[i].curve, list[i].curve, 1e-4);
    }
    // no panels is a list too: nothing is behind the hand
    CHECK(handbacking::Encode({}) == "backing 0");
    CHECK(handbacking::Decode("backing 0", &got) && got.empty());
    CHECK(handbacking::Decode("backing 0\n", &got));
    // refused, and what was there stays
    got = list;
    CHECK(!handbacking::Decode("backing", &got));
    CHECK(!handbacking::Decode("backing x", &got));
    CHECK(!handbacking::Decode("backing -1", &got));
    CHECK(!handbacking::Decode("backing 49", &got));
    CHECK(!handbacking::Decode("backing 1 1 0 0 0 0 1 0 0 0 0 1 0 1 1", &got));            // a number short
    CHECK(!handbacking::Decode("backing 1 1 0 0 0 0 1 0 0 0 0 1 0 1 1 0 7", &got));        // one too many
    CHECK(!handbacking::Decode("backing 1 1 0 0 0 0 1 0 0 0 0 1 0 0 1 0", &got));          // no width
    CHECK(!handbacking::Decode("backing 1 1 0 0 0 0 1 0 0 0 0 1 0 1 nan 0", &got));
    CHECK(!handbacking::Decode("backing 1 1 0 0 inf 0 1 0 0 0 0 1 0 1 1 0", &got));
    CHECK(!handbacking::Decode("backings 0", &got));
    CHECK(got.size() == 2);
    // more than a list holds: the first kMax
    std::vector<Surface> many(handbacking::kMax + 5, list[0]);
    const std::string big = handbacking::Encode(many);
    CHECK(big.size() < handbacking::kMaxBytes);
    CHECK(handbacking::Decode(big.c_str(), &got) && got.size() == handbacking::kMax);
}

void TestTriangles() {
    std::vector<float> t;
    // a flat panel: two triangles over its corners
    handbacking::Triangles({Panel(1, 2, -3, 0, 2, 1, 0)}, &t);
    CHECK(t.size() == 18);
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (size_t i = 0; i + 2 < t.size(); i += 3)
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], t[i + k]), hi[k] = std::max(hi[k], t[i + k]);
    NEAR(lo[0], 0, 1e-5), NEAR(hi[0], 2, 1e-5), NEAR(lo[1], 1.5, 1e-5), NEAR(hi[1], 2.5, 1e-5), NEAR(lo[2], -3, 1e-5), NEAR(hi[2], -3, 1e-5);
    // turned a quarter: its width runs along the room's -z
    handbacking::Triangles({Panel(0, 0, 0, float(M_PI / 2), 2, 1, 0)}, &t);
    lo[2] = 1e9f, hi[2] = -1e9f;
    for (size_t i = 0; i + 2 < t.size(); i += 3) lo[2] = std::min(lo[2], t[i + 2]), hi[2] = std::max(hi[2], t[i + 2]), NEAR(t[i], 0, 1e-5);
    NEAR(lo[2], -1, 1e-5), NEAR(hi[2], 1, 1e-5);
    // a curved one: every corner on the cylinder about (0, *, r), its ends toward the front, its arc the width
    const float r = 1.5f, w = 2.0f;
    handbacking::Triangles({Panel(0, 0, 0, 0, w, 1, r)}, &t);
    CHECK(t.size() > 18 && t.size() % 9 == 0);
    float far = 0, zEnd = 0;
    for (size_t i = 0; i + 2 < t.size(); i += 3) {
        NEAR(std::hypot(t[i], t[i + 2] - r), r, 1e-4);
        if (std::fabs(t[i]) > far) far = std::fabs(t[i]), zEnd = t[i + 2];
    }
    NEAR(far, r * std::sin(w / 2 / r), 1e-4);
    NEAR(zEnd, r * (1 - std::cos(w / 2 / r)), 1e-4);
    // no panels, no triangles (and the last ones are gone)
    handbacking::Triangles({}, &t);
    CHECK(t.empty());
}

void TestPaceAndKeep() {
    handbacking::Pace pace;
    CHECK(pace.Due("backing 0", 1000));
    CHECK(!pace.Due("backing 0", 1500));        // the same list: once a second
    CHECK(pace.Due("backing 0", 2000));
    CHECK(!pace.Due("backing 1 x", 2020));      // a changed one: 20 times a second at most
    CHECK(pace.Due("backing 1 x", 2050));
    CHECK(!pace.Due("backing 1 x", 2100));

    handbacking::Behind behind;
    CHECK(!behind.fresh(0));                     // nothing heard: no list, the hand is drawn whole
    CHECK(!behind.Take("backing 1 oops", 5000) && !behind.fresh(5000));
    const std::string msg = handbacking::Encode({Panel(0, 1, -1, 0, 1, 1, 0)});
    CHECK(behind.Take(msg.c_str(), 5000));
    CHECK(behind.fresh(5000) && behind.fresh(5000 + handbacking::kFreshMs) && !behind.fresh(5001 + handbacking::kFreshMs));
    CHECK(behind.panels() == 1 && behind.triangles().size() == 18);
    CHECK(behind.Take("backing 0", 6000) && behind.fresh(6000) && behind.triangles().empty());
}

// The shared space's outlines (handcontent.h).
void TestContent() {
    using handcontent::Outline;
    const Outline square{0, 0, -1, 1, 0, -1, 1, 1, -1, 0, 1, -1}, tri{2, 0, -2, 3, 0, -2, 2.5f, 1, -2};
    std::vector<float> t;
    const std::string msg = handcontent::Encode({square, tri});
    CHECK(!std::strncmp(msg.c_str(), "content 2 4 ", 12));
    CHECK(handcontent::Decode(msg.c_str(), &t) && t.size() == (2 + 1) * 9);   // a fan each
    NEAR(t[3], 1, 1e-4), NEAR(t[6], 1, 1e-4), NEAR(t[7], 1, 1e-4), NEAR(t[18], 2, 1e-4);
    CHECK(!handcontent::Decode("content 1 2 0 0 0 1 1 1", &t));      // two points are no shape
    CHECK(!handcontent::Decode("content 1 3 0 0 0 1 1 1 2 2", &t));  // short
    CHECK(!handcontent::Decode("content 1 3 0 0 0 1 1 1 2 2 nan", &t));
    CHECK(!handcontent::Decode("content 1 3 0 0 0 1 1 1 2 2 2 2", &t));  // long
    CHECK(!handcontent::Decode("content -1", &t) && !handcontent::Decode("contents 0", &t) && !handcontent::Decode("content 9999999", &t));
    CHECK(t.size() == 27);
    // More than a list holds: the first of them, and they fit the buffer at their longest.
    const Outline ring(std::size_t(60) * 3, -999.9999f);
    const std::string big = handcontent::Encode(std::vector<Outline>(40, ring));
    CHECK(big.size() < handcontent::kMaxBytes && handcontent::Decode(big.c_str(), &t) && t.size() == 20 * 58 * 9);

    handcontent::Content content;
    std::vector<float> out{1, 2, 3};
    CHECK(!content.Add(0, &out));
    CHECK(content.Take(msg.c_str(), 5000) && !content.Take("content x", 5500));
    CHECK(content.count() == 2 && content.fresh(5000 + handcontent::kFreshMs) && !content.fresh(5001 + handcontent::kFreshMs));
    CHECK(content.Add(5000 + handcontent::kFreshMs, &out) && out.size() == 30);
    CHECK(!content.Add(5001 + handcontent::kFreshMs, &out) && out.size() == 30);   // ft-space has gone
    CHECK(content.Take("content 0", 6000) && !content.Add(6000, &out));
}

}  // namespace

int main() {
    TestContent();
    TestWords();
    TestTriangles();
    TestPaceAndKeep();
    std::printf("handbacking-test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
