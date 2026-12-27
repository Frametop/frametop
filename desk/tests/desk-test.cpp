// The desk keyboard without SteamVR or Meta's models: made-up hands over a made-up desk at 60 frames a second, and
// models that say what the test wants. Build and run: just test-c.
#include "../autocorrect.h"
#include "../layout.h"
#include "../places.h"
#include "../relay.h"
#include "../session.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#include <unistd.h>

using namespace desk;

static int failures = 0;
#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond), ++failures; \
    } while (0)

namespace {

constexpr int64_t kFrameNs = 16'666'667;
constexpr float kDesk = 0.72f;   // the desk's height in the room

// A hand flat on the desk, its index fingertip at (x, z) in the room; LIFT metres up.
Hand flat(bool right, float x, float z, float lift = 0) {
    const float s = right ? 1.0f : -1.0f, y = kDesk + lift;
    Hand h;
    h.seen = true, h.confidence = 1;
    for (Vec3 &p : h.pts) p = {x + s * 0.03f, y + 0.02f, z + 0.08f};
    h.pts[kThumbTip] = {x - s * 0.02f, y, z + 0.045f};
    h.pts[kIndexTip] = {x, y, z}, h.pts[kMiddleTip] = {x + s * 0.02f, y, z - 0.005f};
    h.pts[3] = {x + s * 0.04f, y, z}, h.pts[kLittleTip] = {x + s * 0.06f, y, z + 0.01f};
    h.pts[kWrist] = {x + s * 0.03f, y + 0.02f, z + 0.17f};
    h.pts[kIndexKnuckle] = {x, y + 0.02f, z + 0.08f}, h.pts[kLittleKnuckle] = {x + s * 0.06f, y + 0.02f, z + 0.09f};
    return h;
}

// A session whose models do what KEY and TOUCH say.
struct Desk {
    Session s;
    int64_t ns = 1'000'000'000;
    int key = 0;
    bool shift = false;
    TouchReader::Touch touch;
    std::vector<Board> desks;
    bool allowed = true;
    std::vector<Key> typed;
    Touchpad::Mouse mouse;
    int opened = 0, closed = 0, placed = 0;

    Desk() {
        s.keys.reader.set_model([this](const float *, const float *, float *out, KeyReader::State &) {
            std::fill_n(out, KeyReader::kOutputs, 0.0f);
            const auto &a = KeyReader::alphabet();
            for (size_t i = 0; i < a.size(); ++i)
                if (a[i] == key) out[i] = 20;
            out[KeyReader::kSymbols + (shift ? 1 : 0)] = 20;
            return true;
        });
        s.touch.set_model([this](const float *, float *out, TouchReader::State &) {
            for (size_t d = 0; d < TouchReader::kTouchDigits; ++d)
                out[5 * d] = touch.chance[d], out[5 * d + 1] = touch.speed[d][0], out[5 * d + 2] = -touch.speed[d][1];
            return true;
        });
    }
    void step(const Hand &l, const Hand &r) {
        ns += kFrameNs;
        Frame f;
        f.ns = ns, f.hands[0] = l, f.hands[1] = r, f.head_back = {0, 0.5f, 0.86f};
        const Session::Out o = s.step(f, desks, allowed);
        typed.insert(typed.end(), o.keys.begin(), o.keys.end());
        mouse.dx += o.mouse.dx, mouse.dy += o.mouse.dy, mouse.wheel += o.mouse.wheel, mouse.left += o.mouse.left;
        mouse.right_clicks += o.mouse.right_clicks;
        opened += o.opened, closed += o.closed;
        if (o.placed) desks = {*o.placed}, ++placed;
    }
    void run(double secs, const Hand &l, const Hand &r) {
        for (int i = 0; i < static_cast<int>(secs * 60); ++i) step(l, r);
    }
    void rest(double secs = 1) { run(secs, flat(false, -0.05f, 0), flat(true, 0.05f, 0)); }
    void place() { s.place(ns), rest(); }
    // The model names VK for a moment.
    void press(int vk) {
        key = vk, rest(0.1), key = 0, rest(0.1);
    }
    std::string wire() {   // what a program would get
        DownKeys d;
        const std::string e = d.events(typed) + d.release();
        typed.clear();
        return e;
    }
};
std::string tap(int code) { return "1 " + std::to_string(code) + " 1 0 0 0 1 " + std::to_string(code) + " 0 0 0 0"; }

void test_placing() {
    Desk d;
    d.rest();
    CHECK(!d.s.open() && !d.opened);   // hands on a desk nobody set up open nothing
    d.s.place(d.ns);
    d.run(1, flat(false, -0.05f, 0), Hand{});
    CHECK(!d.s.open() && std::string(d.s.missing()) == "both hands");
    d.rest();
    CHECK(d.s.open() && d.placed == 1);
    const Board b = d.s.keys.board();
    CHECK(std::fabs(b.origin.y - kDesk) < 0.002f && std::fabs(b.x.x - 1) < 0.01f && std::fabs(b.origin.x) < 0.002f);
    const Vec3 left = b.mm({-0.05f, kDesk, 0});
    CHECK(std::fabs(left.y) < 10);   // the fingers lie on the home row
    // nobody comes: it gives up
    Desk e;
    e.s.place(e.ns);
    e.run(31, Hand{}, Hand{});
    CHECK(!e.s.placing() && !e.s.open());
}

void test_opens_and_closes() {
    Desk d;
    d.place();
    d.run(5, Hand{}, Hand{});
    CHECK(d.s.open());   // a moment away doesn't close it
    CHECK(!d.s.at(0) && !d.s.at(1));
    d.run(2, Hand{}, Hand{});
    CHECK(!d.s.open() && d.closed == 1);
    d.run(1, flat(false, -0.05f, 0), Hand{});
    CHECK(!d.s.open());   // one hand doesn't
    d.rest(0.5);
    CHECK(d.s.open() && d.opened == 2);
    d.allowed = false;   // a game starts, a real keyboard is connected
    d.rest(0.1);
    CHECK(!d.s.open() && d.closed == 2);
}

void test_typing() {
    Desk d;
    d.place(), d.typed.clear();
    d.press('H'), d.press('I');
    CHECK(d.wire() == tap(35) + " " + tap(23));
    d.press('H');
    CHECK(d.wire() == tap(35));
    d.shift = true, d.press('A'), d.shift = false, d.rest(0.1);
    const std::string got = d.wire();
    CHECK(got == "1 42 1 0 0 0 " + tap(30) + " 1 42 0 0 0 0");
    // nothing stays down when it closes mid-press
    d.shift = true, d.key = 'A', d.rest(0.1), d.allowed = false, d.rest(0.1);
    CHECK(d.wire() == "1 42 1 0 0 0 " + tap(30) + " 1 42 0 0 0 0");
}

void test_shortcuts() {
    ShortcutBar bar;
    std::vector<Key> keys;
    DownKeys wire;
    bar.tap(static_cast<int>(Bar::Copy), keys);
    CHECK(wire.events(keys) == "1 29 1 0 0 0 " + tap(46) + " 1 29 0 0 0 0");
    keys.clear();
    bar.tap(static_cast<int>(Bar::Ctrl), keys), bar.tap(static_cast<int>(Bar::Alt), keys);
    CHECK(keys.empty() && bar.latched(0) && bar.latched(1));
    keys = {{Key::Tap, 'T'}};
    bar.apply(keys);
    CHECK(wire.events(keys) == "1 29 1 0 0 0 1 56 1 0 0 0 " + tap(20) + " 1 56 0 0 0 0 1 29 0 0 0 0");
    CHECK(!bar.any());   // for that one key
    keys = {{Key::Tap, 'T'}};
    bar.apply(keys);
    CHECK(wire.events(keys) == tap(20) && !wire.any());
    bar.tap(static_cast<int>(Bar::Ctrl), keys), bar.tap(static_cast<int>(Bar::Ctrl), keys);
    CHECK(!bar.any());   // a second tap takes it back
}

void test_shortcut_tap() {   // a fingertip coming down on Undo
    Desk d;
    d.place(), d.typed.clear();
    const Vec3 at = d.s.keys.board().room({bar_area(5).x, kBarY, 0});
    const Hand left = flat(false, -0.05f, 0);
    auto pointing = [&](float up) {   // the index lower than the others
        Hand h = flat(true, at.x, at.z, up + 0.01f);
        h.pts[kIndexTip].y -= 0.01f;
        return h;
    };
    for (float up = 0.04f; up > 0; up -= 0.004f) d.step(left, pointing(up));
    d.run(0.2, left, pointing(0));
    CHECK(d.wire() == "1 29 1 0 0 0 " + tap(44) + " 1 29 0 0 0 0");
}

void test_touchpad() {
    Desk d;
    d.place();
    const Board b = d.s.keys.board();
    const Area pad = pad_area(true);
    const Vec3 at = b.room({pad.x, pad.y, 0});
    const Hand left = flat(false, -0.05f, 0), right = flat(true, at.x, at.z);
    d.run(0.2, left, right);
    CHECK(d.s.on_pad() && d.mouse.dx == 0);
    d.touch.chance = {0, 1, 0, 0}, d.touch.speed[1] = {100, 0};   // the index slides right, 100 mm/s
    d.run(0.5, left, right);
    CHECK(d.mouse.dx > 300 && d.mouse.dx < 700 && d.mouse.dy == 0 && d.mouse.left.empty());
    d.touch = {};
    d.run(2, left, right);
    d.mouse = {};
    d.touch.chance = {0, 1, 0, 0};   // a tap
    d.run(0.1, left, right);
    d.touch = {};
    d.run(0.5, left, right);
    CHECK(d.mouse.left == "du" && d.mouse.dx == 0);
    d.mouse = {};
    d.touch.chance = {0, 1, 1, 0};   // with two
    d.run(0.1, left, right);
    d.touch = {};
    d.run(0.5, left, right);
    CHECK(d.mouse.right_clicks == 1 && d.mouse.left.empty());
    // the hand on the pad types nothing; the other still does
    d.typed.clear();
    d.key = 'A', d.run(0.1, left, right), d.key = 0;
    CHECK(d.wire() == tap(30));
    CHECK(mouse_events({3, -2, 120, 0, 0, "du"}) == "2 0 3 2 1 -2 0 0 0 1 272 1 0 0 0 1 272 0 0 0 0 2 11 120 0 0 0");
}

void test_moving() {
    Desk d;
    d.place();
    const Board from = d.s.keys.board();
    const Area h = handle_area(true);
    auto pinch = [&](float dx, bool closed) {
        Hand p = flat(false, 0, 0, 0.02f);
        const Vec3 at = from.room({h.x, h.y, -10}) + Vec3{dx, 0, 0};
        p.pts[kThumbTip] = at, p.pts[kIndexTip] = at + Vec3{closed ? 0.0f : 0.06f, 0, 0};
        return p;
    };
    const Hand right = flat(true, 0.05f, 0);
    d.run(0.2, pinch(0, false), right), d.run(0.1, pinch(0, true), right);
    for (int i = 0; i <= 60; ++i) d.step(pinch(0.1f * static_cast<float>(i) / 60, true), right);
    d.run(0.5, pinch(0.1f, true), right);
    CHECK(d.s.dragging() == 0);
    d.run(0.2, pinch(0.1f, false), right);
    CHECK(d.s.dragging() < 0 && d.placed == 2);
    const Vec3 moved = d.s.keys.board().origin - from.origin;
    CHECK(std::fabs(moved.x - 0.1f) < 0.003f && std::fabs(moved.y) < 0.0005f && std::fabs(moved.z) < 0.003f);
}

void test_places() {
    char path[] = "/tmp/desk-places-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    {
        Places p(path);
        p.remember(7, Board::level({1, 0.7f, 2}, {1, 0, 1}));
        p.remember(7, Board::level({1.2f, 0.71f, 2}, {1, 0, 0}));   // the same desk again
        p.remember(7, Board::level({3, 0.7f, 2}, {1, 0, 0}));
        p.remember(8, Board::level({1, 0.7f, 2}, {1, 0, 0}));
    }
    Places p(path);
    p.load();
    CHECK(p.in(7).size() == 2 && p.in(8).size() == 1 && p.in(9).empty());
    CHECK(std::fabs(p.in(7)[0].origin.x - 1.2f) < 1e-3f);
    CHECK(p.forget(7, {1.2f, 0.7f, 2}) && p.in(7).size() == 1 && !p.forget(9, {1, 0, 2}));
    unlink(path);
}

void test_autocorrect(const char *words) {
    AutoCorrect a;
    std::string err;
    CHECK(a.load(words, err));
    CHECK(a.best("teh", {}) == "the" && a.best("keyboard", {}).empty());
}

}  // namespace

int main(int argc, char **argv) {
    test_placing(), test_opens_and_closes(), test_typing(), test_shortcuts(), test_shortcut_tap(), test_touchpad(), test_moving(), test_places();
    test_autocorrect(argc > 1 ? argv[1] : "desk/words/words_en.txt");
    if (!failures) std::printf("desk-test: all passed\n");
    return failures != 0;
}
