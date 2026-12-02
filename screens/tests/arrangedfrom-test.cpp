// Where the screens were last arranged from (screens/arrangedfrom.h): it goes where the room's panels go,
// so a panel is round it as it was arranged whatever SteamVR does to its coordinates.
#include "../arrangedfrom.h"

#include <cstdio>

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}
static bool near(double a, double b, double tol = 1e-4) { return std::fabs(a - b) < tol; }

struct M {  // as vr::HmdMatrix34_t
    float m[3][4];
};
using namespace posemath;
using arrangedfrom::Frame;
using universefix::Kind;

static bool same(const M &a, const M &b, double tol = 1e-4) {
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
            if (!near(a.m[i][j], b.m[i][j], tol)) return false;
    return true;
}
// A switch whose standing jumped: turned `deg` to the left, the point `from` to `to`.
static universefix::Switch jumped(uint64_t from, uint64_t to, double deg, const double a[3], const double b[3]) {
    universefix::Switch sw;
    sw.from = from, sw.to = to, sw.measured = sw.moved = true;
    sw.jump = universefix::Jump(deg * M_PI / 180, a, b);
    return sw;
}
static M as(const universefix::Pose &p) {
    M m;
    std::memcpy(m.m, p.m, sizeof m.m);
    return m;
}

int main() {
    const uint64_t kTemp = 4396560858472634643ull, kOther = 8397265452905478605ull, kRoom = 7619347082598966940ull;
    const double head[3] = {0.4, 1.1, -0.3}, after[3] = {-1.0, 1.62, 2.2};

    Frame<M> none;
    arrangedfrom::Step(none, Translation<M>(1, 0, 0));
    arrangedfrom::Follow(none, jumped(kTemp, kRoom, 40, head, after), Kind::Temporary);
    check("not told: nothing to carry", !none.known && none.universe == 0);
    check("...and a universe change says it didn't move", !arrangedfrom::Follow(none, jumped(kTemp, kRoom, 40, head, after), Kind::Temporary));

    Frame<M> f = arrangedfrom::Told<M>(0.4, 1.1, -0.3, 25, kTemp);
    check("told: where your head was, and the way it faced, as `head` says them",
          f.known && near(f.at.m[0][3], 0.4) && near(f.at.m[1][3], 1.1) && near(f.at.m[2][3], -0.3) &&
          near(arrangedfrom::YawDeg(f), 25) && f.universe == kTemp);
    check("...level", near(f.at.m[1][1], 1) && near(f.at.m[1][0], 0) && near(f.at.m[1][2], 0));

    // A panel arranged round it: 2 m ahead, a little to the left and up, turned and tilted.
    const M round = PanelPose<M>(-0.3, 0.2, -2.0, 15, -10, 0);
    M panel = Mul(f.at, round);
    {   // SteamVR finds the room: standing jumps, and the panel placed in the temporary universe goes with it
        const universefix::Switch sw = jumped(kTemp, kRoom, 164, head, after);
        panel = Mul(as(sw.jump), panel);
        check("...and says it moved", arrangedfrom::Follow(f, sw, Kind::Temporary));
        check("the temporary universe it was told in is left: it goes by the jump, and the panel is round it as it was",
              same(Mul(Inverse(f.at), panel), round) && near(f.at.m[0][3], after[0]) && near(f.at.m[1][3], after[1]) &&
              near(f.at.m[2][3], after[2]) && near(arrangedfrom::YawDeg(f), 25 + 164 - 360));
        check("...and it is the room's now", f.universe == kRoom);
    }
    {   // the room is lost again: what's of the room stays where it is in it
        const M was = f.at;
        bool moved = arrangedfrom::Follow(f, jumped(kRoom, kTemp, -30, after, head), Kind::Room);
        check("the room it's in is left: it stays, and stays the room's", !moved && same(f.at, was) && f.universe == kRoom);
        moved = arrangedfrom::Follow(f, jumped(kTemp, kRoom, 30, head, after), Kind::Temporary);
        check("...and when the room is back: still there", !moved && same(f.at, was) && f.universe == kRoom);
    }
    {
        Frame<M> t = arrangedfrom::Told<M>(0, 1.6, 0, 0, kTemp);
        const M was = t.at;
        bool moved = arrangedfrom::Follow(t, jumped(kOther, kRoom, 90, head, after), Kind::Temporary);
        check("another temporary universe is left, not its own: it stays", !moved && same(t.at, was) && t.universe == kTemp);
        universefix::Switch still;
        still.from = kTemp, still.to = kOther, still.measured = true;
        moved = arrangedfrom::Follow(t, still, Kind::Temporary);
        check("its own is left and standing didn't jump: it stays where it is, of the new one", !moved && same(t.at, was) && t.universe == kOther);
        moved = arrangedfrom::Follow(t, jumped(kOther, kRoom, 90, head, after), Kind::Temporary);
        check("...so it goes with that one's jump next", moved && !same(t.at, was) && t.universe == kRoom);
    }
    {
        Frame<M> unread = arrangedfrom::Told<M>(0, 1.6, 0, 0, 0);
        const M was = unread.at;
        const bool moved = arrangedfrom::Follow(unread, jumped(0, kRoom, 90, head, after), Kind::Temporary);
        check("told while the universe couldn't be read: it follows none", !moved && same(unread.at, was) && unread.universe == 0);
    }
    {   // a reset: your head as it is then, level, whichever way it tilts
        const M tilted = Mul(Translation<M>(0.4, 1.1, -0.3), PanelPose<M>(0, 0, 0, 25, -20, 8));
        const Frame<M> r = arrangedfrom::At(tilted, kTemp);
        const Frame<M> told = arrangedfrom::Told<M>(0.4, 1.1, -0.3, arrangedfrom::YawDeg(r), kTemp);
        check("a reset: your head's place and yaw, level, of the universe now, as telling them would give",
              r.known && r.universe == kTemp && near(arrangedfrom::YawDeg(r), 25) && same(r.at, told.at) && near(r.at.m[1][1], 1) &&
              near(r.at.m[0][3], 0.4));
    }
    {   // a shared room's shift: every panel by one step, and it with them
        Frame<M> s = arrangedfrom::Told<M>(0.4, 1.1, -0.3, 25, kRoom);
        const M p = Mul(s.at, round);
        const M level = Mul(Translation<M>(0.8, 0.3, -1.2), PanelPose<M>(0, 0, 0, -70, 0, 0));
        arrangedfrom::Step(s, level);
        check("a level step: the panel is round it as it was", same(Mul(Inverse(s.at), Mul(level, p)), round) && s.universe == kRoom);
        const M tilted = Mul(Translation<M>(0, 0.5, 0), PanelPose<M>(0, 0, 0, 40, 30, 10));
        arrangedfrom::Step(s, tilted);
        check("a step that isn't level (none is): it stays level all the same", near(s.at.m[1][1], 1) && near(s.at.m[1][0], 0) && near(s.at.m[1][2], 0) &&
              near(s.at.m[0][0], s.at.m[2][2]) && near(s.at.m[0][2], -s.at.m[2][0]));
    }

    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
