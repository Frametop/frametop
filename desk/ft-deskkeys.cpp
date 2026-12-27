// ft-deskkeys: a keyboard and a touchpad on your desk (desk/README.md). Meta's typing and touchpad models read your hands
// from ft-hands' desk file (hands/include/fh_desk.h); the input relay gets what they type and point as from a keyboard
// and a mouse; the keys are drawn on the desk, under the drawn hands.
//
//   ft-deskkeys [--status S]          run (needs SteamVR; one copy)
//   ft-deskkeys --bench [DIR]         no SteamVR: each model's time for a frame here
//   ft-deskkeys --picture FILE.png    no SteamVR: the keyboard's picture
//
// What you type is never written to the log or anywhere else.
//
// Settings (~/.config/frametop.conf): DESK_KEYBOARD 1|0, DESK_TOUCHPAD right|left|off, DESK_POINTER_SPEED (12: pointer
// pixels for a millimetre), DESK_NATURAL_SCROLL 0|1, DESK_SOUND 0-1 (0.4), DESK_AUTOCORRECT 0|1, DESK_OPACITY 0.2-1 (1),
// HANDS_QUEST (the folder with Meta's models, as ft-hands reads it).
// Commands (datagrams on @ft_deskkeys from this user, replies to the sender):
//   place         both hands flat on the desk for half a second puts the keyboard there
//   toggle        the palm menu's button: places it where no desk is remembered, else turns it off or on
//   on|off|auto   on: with a real keyboard connected too; auto: not then (the start)
//   forget        the desk nearest your head is forgotten
//   state         -> a line of what it's doing
#include "models.h"
#include "picture.h"
#include "places.h"
#include "relay.h"
#include "session.h"
#include "sound.h"

#include "../conf/ft_conf.h"
#include "../conf/ft_pinlock.h"
#include "../hands/include/fh_desk.h"
#include "../hands/include/fh_headpose.h"
#include "../hands/include/fh_shm.hpp"
#include "../hands/track/ortrun.h"
#include "../screens/overlaytex.h"

#include <fcntl.h>
#include <limits.h>
#include <openvr.h>
#include <unistd.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <chrono>
#include <csignal>
#include <cstring>
#include <deque>
#include <thread>

namespace {

using namespace desk;

volatile std::sig_atomic_t g_stop = 0;
void Stop(int) { g_stop = 1; }

int64_t MonoNs() { return std::chrono::steady_clock::now().time_since_epoch().count(); }
std::string Home() { return std::getenv("HOME") ? std::getenv("HOME") : ""; }
std::string ModelDir() {
    std::string dir = ft_conf::Setting("HANDS_QUEST", "");
    if (dir.empty()) dir = "~/.local/share/frametop-research/quest3";
    return dir.rfind("~/", 0) == 0 ? Home() + dir.substr(1) : dir;
}

struct Settings {
    bool on = true, pad = true, pad_right = true, correct = false;
    float sound = 0.4f, opacity = 1;
    TouchpadSettings touch;
};
Settings ReadSettings() {
    const auto conf = ft_conf::Read();
    Settings s;
    s.on = ft_conf::Setting("DESK_KEYBOARD", "1") != "0";
    const std::string pad = ft_conf::Setting("DESK_TOUCHPAD", "right");
    s.pad = pad != "off" && pad != "0", s.pad_right = pad != "left";
    s.correct = ft_conf::Setting("DESK_AUTOCORRECT", "0") == "1";
    s.sound = std::clamp(float(ft_conf::Double(conf, "DESK_SOUND", 0.4)), 0.0f, 1.0f);
    s.opacity = std::clamp(float(ft_conf::Double(conf, "DESK_OPACITY", 1)), 0.2f, 1.0f);
    s.touch.gain = std::clamp(float(ft_conf::Double(conf, "DESK_POINTER_SPEED", 12)), 1.0f, 100.0f);
    s.touch.natural_scroll = ft_conf::Setting("DESK_NATURAL_SCROLL", "0") == "1";
    return s;
}

bool OpenRuntime(std::string &err) {
    const std::string lib = find_runtime();
    if (lib.empty()) return err = "no ONNX Runtime", false;
    return OrtModel::open_runtime(lib, err);
}

int Bench(const std::string &dir) {
    std::string err;
    if (!OpenRuntime(err)) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
    const auto typing = load_typing(dir, err);
    if (!typing) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
    const auto touch = load_touchpad(dir, err);
    if (!touch) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
    KeyReader::State ks;
    TouchReader::State ts;
    std::vector<float> feat(2 * KeyReader::kPerHand, 0.1f), lat(2 * kFeatures, 0.1f), in(TouchReader::kInput, 0.1f);
    float out[KeyReader::kOutputs], fingers[TouchReader::kTouchDigits * 5];
    auto time = [](const char *what, auto &&run) {
        std::vector<double> ms;
        for (int i = 0; i < 400; ++i) {
            const int64_t t = MonoNs();
            if (!run()) return void(std::printf("%s: it failed\n", what));
            ms.push_back(double(MonoNs() - t) / 1e6);
            std::this_thread::sleep_for(std::chrono::milliseconds(8));   // (as at the tracker's rate: caches and clocks cool)
        }
        std::sort(ms.begin(), ms.end());
        std::printf("%s: %.2f ms a frame (median), %.2f the slowest tenth\n", what, ms[200], ms[360]);
    };
    time("typing", [&] { return typing(feat.data(), lat.data(), out, ks); });
    time("touchpad", [&] { return touch(in.data(), fingers, ts); });
    return 0;
}

int DrawPicture(const char *path) {
    Picture p;
    Look look;
    look.lit = {'G', -5};
    p.draw(look);
    return stbi_write_png(path, p.width(), p.height(), 4, p.pixels().data(), p.width() * 4) ? 0 : 1;
}

// The head's pose at a frame's capture time, from the poses of the last while.
class HeadHistory {
public:
    bool update(int64_t ns) {
        vr::TrackedDevicePose_t pose;
        vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseRawAndUncalibrated, 0, &pose, 1);
        if (!pose.bPoseIsValid) return false;
        past_.push_back({ns, pose.mDeviceToAbsoluteTracking});
        while (ns - past_.front().ns > 300'000'000) past_.pop_front();
        return true;
    }
    bool at(int64_t ns, vr::HmdMatrix34_t &out) const {
        return fhhead::At(past_, ns, [](const Past &p) { return p.ns; }, [](const Past &p) { return p.head; }, out);
    }
    Vec3 now() const {
        const auto &m = past_.back().head.m;
        return {m[0][3], m[1][3], m[2][3]};
    }
    bool any() const { return !past_.empty(); }

private:
    struct Past {
        int64_t ns;
        vr::HmdMatrix34_t head;
    };
    std::deque<Past> past_;
};

// ft-hands' newest step, in the room. False when there's nothing new.
class HandsIn {
public:
    bool read(const HeadHistory &head, Frame &out) {
        fh_desk_t d;
        if (!file_.Read(&d, sizeof d, offsetof(fh_desk_t, seq)) || d.version != FH_DESK_VERSION || int64_t(d.capture_ns) == last_) return false;
        vr::HmdMatrix34_t h;
        if (!head.at(int64_t(d.capture_ns), h)) return false;
        last_ = int64_t(d.capture_ns);
        out = {};
        out.ns = last_;
        out.head_back = {h.m[0][2], h.m[1][2], h.m[2][2]};
        for (uint32_t k = 0; k < std::min<uint32_t>(d.nhands, FH_DESK_HANDS); ++k) {
            const fh_desk_hand_t &in = d.hands[k];
            Hand &hand = out.hands[(in.flags & FH_DESK_RIGHT) != 0];
            hand.seen = true, hand.confidence = in.confidence;
            for (size_t i = 0; i < kPoints; ++i) {
                float r[3];
                for (int a = 0; a < 3; ++a)
                    r[a] = h.m[a][0] * in.pts[i][0] + h.m[a][1] * in.pts[i][1] + h.m[a][2] * in.pts[i][2] + h.m[a][3];
                hand.pts[i] = {r[0], r[1], r[2]};
            }
            std::copy_n(in.features, kFeatures, hand.features.begin());
        }
        return true;
    }
    int64_t last() const { return last_; }

private:
    fh::ShmFile file_{"desk", FH_DESK_MAGIC, sizeof(fh_desk_t)};
    int64_t last_ = 0;
};

// The picture's overlay, lying on the desk under the drawn hands (sort order 100, screens/handview.cpp).
class DeskOverlay {
public:
    bool open() {
        auto *ov = vr::VROverlay();
        if (ov->CreateOverlay("frametop.deskkeys", "Frametop: desk keyboard", &h_) != vr::VROverlayError_None) return false;
        ov->SetOverlayInputMethod(h_, vr::VROverlayInputMethod_None);
        ov->SetOverlaySortOrder(h_, 90);
        return true;
    }
    void close() {
        if (h_ == vr::k_ulOverlayHandleInvalid) return;
        overlaytex::Forget(h_);
        vr::VROverlay()->DestroyOverlay(h_);
        h_ = vr::k_ulOverlayHandleInvalid;
    }
    void show(const Board &b, const Look &look, float opacity) {
        constexpr float kBelowTipsMm = 6;   // the desk is about this far below the fingertip points
        auto *ov = vr::VROverlay();
        if (picture_.draw(look)) overlaytex::Stream(h_, picture_.pixels().data(), picture_.width(), picture_.height());
        const Area e = Picture::extent(look.pad_right);
        const Vec3 at = b.room({e.x, e.y, kBelowTipsMm}), up = b.y * -1.0f, out = b.z * -1.0f;
        const vr::HmdMatrix34_t m = {{{b.x.x, up.x, out.x, at.x}, {b.x.y, up.y, out.y, at.y}, {b.x.z, up.z, out.z, at.z}}};
        ov->SetOverlayTransformAbsolute(h_, vr::TrackingUniverseRawAndUncalibrated, &m);
        ov->SetOverlayWidthInMeters(h_, e.w / 1000);
        ov->SetOverlayAlpha(h_, opacity);
        if (!shown_) ov->ShowOverlay(h_), shown_ = true;
    }
    void hide() {
        if (shown_) vr::VROverlay()->HideOverlay(h_), shown_ = false;
    }

private:
    vr::VROverlayHandle_t h_ = vr::k_ulOverlayHandleInvalid;
    Picture picture_;
    bool shown_ = false;
};

class Program {
public:
    int run(double status_s);

private:
    enum class Mode { Auto, On, Off } mode_ = Mode::Auto;
    void apply_settings();
    bool load_models();
    bool allowed() const;
    void command(const Relay::Command &c);
    void toggle();
    void take(const Session::Out &out);
    void ask_full_rate(int64_t ns);
    std::string state() const;
    const Board *desk_near(float metres) const;

    Settings set_;
    Session session_;
    Relay relay_;
    Places places_{Home() + "/.config/frametop-desks.txt"};
    Clicks clicks_;
    HeadHistory head_;
    uint64_t universe_ = 0;
    std::vector<Board> desks_;   // this room's
    bool loaded_ = false, tried_ = false;
    std::string why_not_;
    int64_t rate_ns_ = 0, hint_ns_ = 0;
    int typed_ = 0, frames_ = 0;
    double work_ms_ = 0;
};

void Program::apply_settings() {
    set_ = ReadSettings();
    session_.pad_on = set_.pad, session_.pad_right = set_.pad_right;
    session_.pad.configure(set_.touch);
    std::string err;
    if (set_.correct && !session_.correct.loaded()) {
        char exe[PATH_MAX] = "";
        if (realpath("/proc/self/exe", exe)) *std::strrchr(exe, '/') = 0;
        if (!session_.correct.load(std::string(exe) + "/../words/words_en.txt", err)) std::fprintf(stderr, "autocorrect: %s\n", err.c_str());
    }
}

bool Program::load_models() {
    if (tried_) return loaded_;
    tried_ = true;
    const std::string dir = ModelDir();
    std::string err;
    if (OpenRuntime(err))
        if (auto typing = load_typing(dir, err)) {
            session_.keys.reader.set_model(std::move(typing));
            loaded_ = true;
            if (auto touch = load_touchpad(dir, err)) session_.touch.set_model(std::move(touch));
            else session_.pad_on = set_.pad = false;
        }
    if (!err.empty()) std::fprintf(stderr, "models: %s\n", err.c_str());
    why_not_ = loaded_ ? "" : err;
    if (loaded_) std::printf("models: %s\n", dir.c_str());
    return loaded_;
}

bool Program::allowed() const {
    if (!set_.on || mode_ == Mode::Off || !loaded_ || !ft_pin_allowed()) return false;
    if (mode_ == Mode::Auto && relay_.real_keyboard()) return false;
    return access((fh::RuntimeDir() + "/in-game").c_str(), F_OK) != 0 || vr::VROverlay()->IsDashboardVisible();
}

const Board *Program::desk_near(float metres) const {
    const Board *best = nullptr;
    if (!head_.any()) return nullptr;
    const Vec3 me = head_.now();
    for (const Board &b : desks_) {
        const float d = std::hypot(b.origin.x - me.x, b.origin.z - me.z);
        if (d < metres) metres = d, best = &b;
    }
    return best;
}

void Program::toggle() {
    if (session_.placing()) {
        session_.cancel_placing();
        relay_.notice(0, "", "");
    } else if (!allowed()) {
        mode_ = Mode::On;
        if (!desk_near(1.2f)) session_.place(MonoNs());
    } else if (!desk_near(1.2f)) {
        session_.place(MonoNs());
    } else {
        mode_ = Mode::Off;
    }
}

void Program::command(const Relay::Command &c) {
    const std::string &t = c.text;
    if (t == "place" || t == "toggle" || t == "on") {
        if (!load_models()) {
            relay_.notice(6, "Desk keyboard isn't ready", "It needs the typing models from your Quest 3: Hands page in Settings");
            return relay_.answer(c, "error " + why_not_);
        }
        if (t != "on" && access((fh::RuntimeDir() + "/desk").c_str(), F_OK) != 0) {
            relay_.notice(6, "Desk keyboard isn't ready", "It needs the Quest 3 hand model: Hands page in Settings");
            return relay_.answer(c, "error ft-hands gives no hands for it (HANDS_ENGINE=quest)");
        }
        if (t == "toggle") toggle();
        else mode_ = Mode::On;
        if (t == "place") session_.place(MonoNs());
        relay_.answer(c, "ok " + state());
    } else if (t == "off" || t == "auto") {
        mode_ = t == "off" ? Mode::Off : Mode::Auto;
        relay_.answer(c, "ok " + state());
    } else if (t == "forget") {
        const Board *b = desk_near(2);
        const bool gone = b && places_.forget(universe_, b->origin);
        desks_ = places_.in(universe_);
        relay_.answer(c, gone ? "ok" : "error no desk here");
    } else if (t == "reload") {
        apply_settings();
        relay_.answer(c, "ok");
    } else if (t == "state") {
        relay_.answer(c, "ok " + state());
    } else {
        relay_.answer(c, "error place|toggle|on|off|auto|forget|reload|state");
    }
}

std::string Program::state() const {
    const char *mode = mode_ == Mode::On ? "on" : mode_ == Mode::Off ? "off" : "auto";
    char s[240];
    std::snprintf(s, sizeof s, "%s, %s%s, %zu desk%s here, %d keys, %.2f ms a frame%s%s", mode,
                  session_.placing() ? "placing" : session_.open() ? "open" : allowed() ? "waiting for hands" : "not now",
                  relay_.real_keyboard() ? " (a real keyboard is connected)" : "", desks_.size(), desks_.size() == 1 ? "" : "s", typed_,
                  frames_ ? work_ms_ / frames_ : 0.0, why_not_.empty() ? "" : ", ", why_not_.c_str());
    return s;
}

void Program::take(const Session::Out &out) {
    if (!out.keys.empty()) relay_.type(out.keys);
    if (out.mouse.any()) relay_.point(out.mouse);
    if (out.clicks) clicks_.play(out.big), typed_ += out.clicks;
    if (out.placed && universe_) {
        places_.remember(universe_, *out.placed);
        desks_ = places_.in(universe_);
    }
    if (out.opened) std::printf("open\n"), clicks_.start(set_.sound), relay_.notice(0, "", "");
    if (out.closed) std::printf("closed: %s\n", state().c_str()), clicks_.stop();
    if (out.gave_up) relay_.notice(4, "No desk keyboard", "Both hands never rested flat together. Try again from the palm menu");
}

// ft-hands tracks a still hand slower; typing wants every frame (hands/track/main.cpp's want-hz, which lapses after a second).
void Program::ask_full_rate(int64_t ns) {
    if (ns - rate_ns_ < 400'000'000) return;
    rate_ns_ = ns;
    const int fd = ::open((fh::RuntimeDir() + "/want-hz").c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return;
    if (write(fd, "60\n", 3) != 3) std::perror("want-hz");
    close(fd);
}

int Program::run(double status_s) {
    std::string err;
    if (!relay_.open(err)) return std::fprintf(stderr, "%s (another copy running?)\n", err.c_str()), 1;
    // Background first, so we never start vrserver, as Frametop's other SteamVR clients.
    vr::EVRInitError e = vr::VRInitError_None;
    vr::VR_Init(&e, vr::VRApplication_Background);
    if (e == vr::VRInitError_None) vr::VR_Shutdown(), vr::VR_Init(&e, vr::VRApplication_Overlay);
    if (e != vr::VRInitError_None) return std::fprintf(stderr, "openvr: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription(e)), 1;
    DeskOverlay overlay;
    if (!overlay.open()) return std::fprintf(stderr, "can't create the overlay (another copy running?)\n"), 1;
    apply_settings();
    places_.load();
    HandsIn hands;
    int64_t status_ns = MonoNs(), slow_ns = 0, frame_ns = 0;
    float alpha = 0;
    while (!g_stop) {
        const int64_t now = MonoNs();
        vr::VREvent_t ev;
        while (vr::VRSystem()->PollNextEvent(&ev, sizeof ev))
            if (ev.eventType == vr::VREvent_Quit) vr::VRSystem()->AcknowledgeQuit_Exiting(), g_stop = 1;
        if (now - slow_ns > 500'000'000) {
            slow_ns = now;
            const uint64_t u = vr::VRSystem()->GetUint64TrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_CurrentUniverseId_Uint64);
            if (u != universe_) {
                // Another room, or this one found again: the places in it aren't where they were. (A height learned
                // meanwhile is still the old room's.)
                Frame gone;
                gone.ns = now;
                if (session_.open()) take(session_.step(gone, {}, false));
                universe_ = u, desks_ = places_.in(u);
            }
            if (set_.on && !desks_.empty()) load_models();
        }
        for (const Relay::Command &c : relay_.commands()) command(c);

        const bool active = session_.open() || session_.placing();
        Frame f;
        if (head_.update(now) && (active || (loaded_ && !desks_.empty()))) {
            // No new step for a while (no hand in view, or ft-hands gone) is a frame without hands.
            const bool fresh = hands.read(head_, f);
            if (!fresh && now - frame_ns > 200'000'000) f.ns = now;
            if (f.ns) {
                frame_ns = now;
                const Session::Out out = session_.step(f, desks_, allowed());
                work_ms_ += double(MonoNs() - now) / 1e6, ++frames_;
                take(out);
            }
        }
        if (session_.placing() && now - hint_ns_ > 700'000'000) {
            hint_ns_ = now;
            const std::string missing = session_.missing();
            relay_.notice(1.6, "Rest both hands flat on your desk", missing.empty() ? "Hold still" : "Still needed: " + missing);
        }
        const bool at[2] = {session_.open() && session_.at(0), session_.open() && session_.at(1)};
        relay_.step(now, session_.open(), session_.pad_on, at);
        if (active) ask_full_rate(now);

        alpha = std::clamp(alpha + (session_.open() ? 0.05f : -0.08f), 0.0f, 1.0f);
        if (alpha > 0 && session_.keys.board().valid) {
            Look look;
            look.pad_right = set_.pad_right, look.caps = session_.caps(), look.shift = session_.keys.reader.shift();
            for (int i = 0; i < 3; ++i) look.latched[size_t(i)] = session_.keys.bar().latched(i);
            look.touching = session_.on_pad() ? session_.pad.fingers() : 0, look.dragging = session_.dragging() >= 0;
            look.lit = session_.lit(now);
            overlay.show(session_.keys.board(), look, alpha * set_.opacity);
        } else {
            overlay.hide();
        }
        if (status_s > 0 && double(now - status_ns) / 1e9 > status_s) {
            status_ns = now;
            if (frames_) std::printf("%s\n", state().c_str());
            frames_ = 0, work_ms_ = 0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(session_.open() || alpha > 0 ? 3 : active || (loaded_ && !desks_.empty()) ? 12 : 100));
    }
    relay_.close_devices();
    overlay.close();
    overlaytex::Shutdown();
    vr::VR_Shutdown();
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    double status_s = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--bench") return Bench(i + 1 < argc ? argv[i + 1] : ModelDir());
        if (a == "--picture" && i + 1 < argc) return DrawPicture(argv[i + 1]);
        if (a == "--status" && i + 1 < argc) status_s = std::atof(argv[++i]);
        else return std::fprintf(stderr, "usage: ft-deskkeys [--status S] | --bench [DIR] | --picture FILE.png\n"), 2;
    }
    std::signal(SIGINT, Stop);
    std::signal(SIGTERM, Stop);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    return Program().run(status_s);
}
