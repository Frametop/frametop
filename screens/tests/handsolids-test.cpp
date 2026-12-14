// Offline tests for handsolids.h: the list of the shared space's things ft-space sends
// ft-handview, and their meshes' files (round trips, and what's refused).
//
// Build and run: the justfile's test-c.
#include "../handsolids.h"

#include <cstdio>

namespace {

int g_fail = 0, g_checks = 0;
void Check(bool ok, int line, const char *what) {
    ++g_checks;
    if (!ok) ++g_fail, std::printf("handsolids-test.cpp:%d: FAILED: %s\n", line, what);
}
#define CHECK(cond) Check((cond), __LINE__, #cond)

using handsolids::Thing;

Thing A(uint32_t mesh, uint32_t count) {
    Thing t;
    t.mesh = mesh, t.count = count, t.flags = handsolids::kSolid, t.radius = 0.1f;
    t.world[0] = t.world[5] = t.world[10] = 1, t.world[3] = float(mesh);
    return t;
}

void TestList() {
    const std::vector<Thing> list = {A(1, 36), A(2, 3)};
    const std::string msg = handsolids::Encode(7, list);
    handsolids::List got;
    CHECK(!got.fresh(0));
    CHECK(handsolids::Is(msg.data(), msg.size()) && got.Take(msg.data(), msg.size(), 100));
    CHECK(got.session() == 7 && got.things().size() == 2 && got.things()[1].mesh == 2 && got.things()[1].world[3] == 2);
    CHECK(got.fresh(100 + handsolids::kFreshNs) && !got.fresh(101 + handsolids::kFreshNs));
    // none is a list too
    const std::string none = handsolids::Encode(7, {});
    CHECK(got.Take(none.data(), none.size(), 0) && got.things().empty());
    // refused, and what was there stays
    CHECK(got.Take(msg.data(), msg.size(), 0));
    CHECK(!got.Take(msg.data(), msg.size() - 1, 0) && !got.Take(msg.data(), 12, 0) && !got.Take("solids 1", 8, 0));
    auto refused = [&](Thing t) {
        const std::string bad = handsolids::Encode(7, {t});
        return !got.Take(bad.data(), bad.size(), 0);
    };
    Thing t = A(1, 36);
    t.count = 35;
    CHECK(refused(t));
    t = A(0, 36);
    CHECK(refused(t));
    t = A(1, 36), t.world[6] = NAN;
    CHECK(refused(t));
    t = A(1, 36), t.radius = -1;
    CHECK(refused(t));
    CHECK(got.things().size() == 2);
    // more than a list holds: the first of them
    const std::string big = handsolids::Encode(7, std::vector<Thing>(handsolids::kMost + 9, A(3, 3)));
    CHECK(big.size() + (handsolids::kMostPlanes - 1) * sizeof(handfront::Plane) == handsolids::kMaxBytes && got.Take(big.data(), big.size(), 0) && got.things().size() == handsolids::kMost);
    // where the space's picture stands: the last one too, for a moment
    handfront::Plane one{{0, 1, -1}, {0, 0, 1}}, two{{0, 1, -2}, {0, 0, 1}};
    handsolids::List stood;
    auto say = [&](const handfront::Plane *p, int64_t at) {
        const std::string m = handsolids::Encode(7, list, p);
        return stood.Take(m.data(), m.size(), at);
    };
    CHECK(say(nullptr, 0) && stood.planes(0).empty() && stood.stands() == 0);
    CHECK(say(&one, 0) && say(&one, 1000) && stood.planes(1000).size() == 1 && stood.stands() == 1);
    CHECK(say(&two, 2000) && stood.planes(2000).size() == 2 && stood.stands() == 2);
    CHECK(stood.planes(200'000'000).size() == 1 && stood.planes(200'000'000)[0].at[2] == -2);
    CHECK(say(nullptr, 200'000'000) && stood.planes(400'000'000).empty() && stood.stands() == 3);
    CHECK(say(&two, 400'000'000) && stood.planes(400'000'000).size() == 1 && stood.planes(1'000'000'000).empty());
    one.out[1] = NAN;
    CHECK(!say(&one, 0));
    // the space's detail window stands in a plane of its own, after the sheet's; a list with the
    // sheet alone is as it was, so an older space is still heard
    one.out[1] = 0;
    const handfront::Plane window{{.2f, 1, -.5f}, {0, .6f, .8f}};
    const std::string alone = handsolids::Encode(7, list, &one), both = handsolids::Encode(7, list, {one, window});
    CHECK(alone == handsolids::Encode(7, list, std::vector<handfront::Plane>{one}) && both.size() == alone.size() + sizeof(handfront::Plane));
    handsolids::List stands;
    CHECK(stands.Take(both.data(), both.size(), 0) && stands.planes(0).size() == 2 && stands.planes(0)[1].at[2] == -.5f && stands.stands() == 1);
    CHECK(stands.Take(both.data(), both.size(), 1000) && stands.stands() == 1);
    CHECK(stands.Take(alone.data(), alone.size(), 10'000'000) && stands.stands() == 2 && stands.planes(20'000'000).size() == 2 &&
          stands.planes(200'000'000).size() == 1);
    const std::string many = handsolids::Encode(7, list, {one, window, window, window, window});
    CHECK(handsolids::List().Take(many.data(), many.size(), 0) &&
          many.size() == alone.size() + (handsolids::kMostPlanes - 1) * sizeof(handfront::Plane));
    std::string cut = both;
    cut.pop_back();
    CHECK(!handsolids::List().Take(cut.data(), cut.size(), 0));
    // ft-handview's other words aren't it
    CHECK(!handsolids::Is("backing 0", 9) && !handsolids::Is("solids", 6));
}

void TestMesh() {
    handsolids::Mesh m, got;
    m.pos = {0, 0, 0, 1, 0, 0, 0, 1, 0}, m.idx = {0, 1, 2};
    const std::string file = handsolids::EncodeMesh(m);
    CHECK(handsolids::DecodeMesh(file, &got) && got.pos == m.pos && got.idx == m.idx);
    CHECK(!handsolids::DecodeMesh(file.substr(0, file.size() - 1), &got) && !handsolids::DecodeMesh(file + "x", &got) && !handsolids::DecodeMesh("", &got));
    m.idx = {0, 1, 3};
    CHECK(!handsolids::DecodeMesh(handsolids::EncodeMesh(m), &got));   // not one of its vertices
    m.idx = {0, 1};
    CHECK(!handsolids::DecodeMesh(handsolids::EncodeMesh(m), &got));
    m.idx = {0, 1, 2}, m.pos[4] = INFINITY;
    CHECK(!handsolids::DecodeMesh(handsolids::EncodeMesh(m), &got));
    CHECK(got.pos.size() == 9);
    CHECK(handsolids::MeshName(12, 3) == "12-3");
}

}  // namespace

int main() {
    TestList();
    TestMesh();
    std::printf("handsolids-test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
