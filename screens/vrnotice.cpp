// A notice in the wearer's view: "notice SECONDS TITLE[|DETAIL]" and "notice off" on @ft_screens
// (compositor.c passes them to ft_vr_notice). For what Frametop is about to do to the wearer, or has done,
// where a desktop popup is too easy to miss: the camera watcher says it before it takes head tracking away
// to bring the upper cameras back in step (hands/ft-camwatch). Its look is noticeart.h's: a pill low in
// view, 1 m out, that follows the head, so it stays put while head tracking is away. It takes no input:
// lasers pass through. A new one replaces the one showing; nothing queues.
//
// ft-screens puts one up itself the moment SteamVR loses head tracking (NoticeHeadTracking: the screens
// go out of view that tick, and the watcher only knows why some 3 s later: user, 2026-12-08, of its
// notice, "still showed up after the headset had turned off"). It gives way to any other notice, and
// goes when head tracking is back. Not while the headset is off: taking it off drops head tracking too.
#include "vr.h"
#include "vrpanel.h"
#include "overlaytex.h"
#include "noticeart.h"

#include <cmath>
#include <cstdio>

namespace ftvr {
namespace {

struct ViewNotice {
    vr::VROverlayHandle_t overlay = vr::k_ulOverlayHandleInvalid;
    noticeart::Notice now;
    int64_t untilMs = 0;
    bool shown = false, drawn = false;
    int px = 0;               // its texture's width
} g_notice;
constexpr const char *kNoticeKey = "frametop.notice";
constexpr double kMpp = 0.0004;   // metres a pixel at 1 m, as dictation's pill (vrvoice.cpp)
constexpr double kDown = 0.2;     // m under the view's centre at 1 m: over dictation's pill when both show
constexpr char kLostTitle[] = "Head tracking lost";
constexpr char kLostDetail[] = "Your screens come back with it";
constexpr double kLostSeconds = 20;

void Put(const noticeart::Notice &n) {
    g_notice.now = n, g_notice.drawn = false;
    g_notice.untilMs = NowMs() + int64_t(n.seconds * 1000);
    std::printf("notice: %.1f s \"%s\"%s%s\n", n.seconds, n.title.c_str(), n.detail.empty() ? "" : " | ", n.detail.c_str());
}

void Hide() {
    if (g_notice.shown) PinHide(g_notice.overlay);
    g_notice.shown = false;
}

}  // namespace

// Each tick.
void UpdateNotice() {
    if (NowMs() >= g_notice.untilMs || g_paused) return Hide();
    if (g_notice.overlay == vr::k_ulOverlayHandleInvalid) {
        if (vr::VROverlay()->CreateOverlay(kNoticeKey, "Frametop: notice", &g_notice.overlay) != vr::VROverlayError_None) {
            g_notice.overlay = vr::k_ulOverlayHandleInvalid;
            return;
        }
        vr::VROverlay()->SetOverlayInputMethod(g_notice.overlay, vr::VROverlayInputMethod_None);
        vr::VROverlay()->SetOverlaySortOrder(g_notice.overlay, 13);
        g_notice.drawn = false;
    }
    if (!g_notice.drawn) {
        const noticeart::Art a = noticeart::Draw(g_notice.now);
        overlaytex::Set(g_notice.overlay, a.px.data(), a.w, a.h);
        g_notice.px = a.w, g_notice.drawn = true;
    }
    vr::VROverlay()->SetOverlayWidthInMeters(g_notice.overlay, float(g_notice.px * kMpp));
    // (pitch: the direction it's seen from, down to it; PanelPose)
    const Mat rel = PanelPose(0, -kDown, -1.0, 0, -std::atan2(kDown, 1.0) * 180 / M_PI, 0);
    vr::VROverlay()->SetOverlayTransformTrackedDeviceRelative(g_notice.overlay, vr::k_unTrackedDeviceIndex_Hmd, &rel);
    if (!g_notice.shown) PinShow(g_notice.overlay);
    g_notice.shown = true;
}

// SteamVR lost head tracking (its temporary universe, vr.cpp's FollowUniverse), or has it back.
void NoticeHeadTracking(bool lost) {
    const bool showing = NowMs() < g_notice.untilMs, ours = showing && g_notice.now.title == kLostTitle;
    // Taking the headset off drops head tracking too (SteamVR's standby, 2026-12-08): nobody to tell
    const auto level = vr::VRSystem()->GetTrackedDeviceActivityLevel(vr::k_unTrackedDeviceIndex_Hmd);
    const bool worn = level == vr::k_EDeviceActivityLevel_UserInteraction || level == vr::k_EDeviceActivityLevel_UserInteraction_Timeout;
    if (lost && !showing && worn) {   // (another notice says more: the watcher's, during its own repair)
        noticeart::Notice n;
        n.seconds = kLostSeconds, n.title = kLostTitle, n.detail = kLostDetail;
        Put(n);
    } else if (!lost && ours) {
        g_notice.untilMs = 0;
        std::printf("notice: off (head tracking is back)\n");
    } else {
        return;
    }
    std::fflush(stdout);
}

}  // namespace ftvr

// The words after "notice ". False: not a notice (compositor.c answers with the usage).
bool ft_vr_notice(const char *words) {
    using namespace ftvr;
    noticeart::Notice n;
    if (!noticeart::Parse(words, &n)) return false;
    if (n.off) {
        g_notice.untilMs = 0;
        std::printf("notice: off\n");
    } else {
        Put(n);
    }
    std::fflush(stdout);
    return true;
}
