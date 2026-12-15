// Exercise the actual glass with a moving, curved keyboard and two kinds of lasers.
#include "../glass/glass.h"

#include <cassert>

namespace {
using namespace vr;

struct Overlays {
    bool visible = false;
    float width = .6f, bend = .1013f;
    float glassWidth = 0, glassBend = 0;
    HmdMatrix34_t pose{}, glassPose{};

    void FindOverlay(const char *key, VROverlayHandle_t *h) {
        assert(std::string_view(key) == "org.framekeyboard.panel");
        *h = 42;
    }
    EVROverlayError GetOverlayTransformAbsolute(VROverlayHandle_t h, ETrackingUniverseOrigin *origin, HmdMatrix34_t *p) {
        assert(h == 42);
        *origin = TrackingUniverseStanding;
        *p = pose;
        return VROverlayError_None;
    }
    EVROverlayError GetOverlayWidthInMeters(VROverlayHandle_t, float *w) {
        *w = width;
        return VROverlayError_None;
    }
    void GetOverlayCurvature(VROverlayHandle_t, float *b) { *b = bend; }
    void SetOverlayTransformAbsolute(VROverlayHandle_t h, ETrackingUniverseOrigin, HmdMatrix34_t *p) {
        assert(h == 17);
        glassPose = *p;
    }
    void SetOverlayWidthInMeters(VROverlayHandle_t h, float w) { assert(h == 17); glassWidth = w; }
    void SetOverlayCurvature(VROverlayHandle_t h, float b) { assert(h == 17); glassBend = b; }
    void SetOverlayRaw(VROverlayHandle_t, void *, uint32_t, uint32_t, uint32_t) {}
    void SetOverlayMouseScale(VROverlayHandle_t, const HmdVector2_t *) {}
    void HideOverlay(VROverlayHandle_t h) { assert(h == 17); visible = false; }
    void ShowOverlay(VROverlayHandle_t h) { assert(h == 17); visible = true; }
};
}  // namespace

int main() {
    Overlays ov;
    ov.pose.m[0][0] = ov.pose.m[1][1] = ov.pose.m[2][2] = 1;
    FILE *out = std::tmpfile();
    assert(out);
    kbglass::Glass glass(&ov, 17, out);
    auto read = [&] {
        std::rewind(out);
        char line[128];
        std::string words;
        while (std::fgets(line, sizeof line, out)) words += line;
        return words;
    };
    glass.Command("place 1 0 0 0 0 1 0 0 0 0 1 0 0.6 0.3");
    glass.Command("show");
    glass.Sync(false);
    assert(ov.visible && ov.glassBend == ov.bend);
    ov.pose.m[0][3] = .2f;
    ov.width = .8f;
    glass.Sync(false);
    assert(ov.glassPose.m[0][3] == .2f && ov.glassWidth == .8f);
    assert(ov.glassPose.m[2][3] > 0);  // between the laser and the desktop

    auto event = [&](int side, const char *model, uint32_t type, float x) {
        VREvent_t ev{};
        ev.eventType = type;
        ev.data.mouse.button = VRMouseButton_Left;
        ev.data.mouse.x = x;
        ev.data.mouse.y = 128;
        glass.Event(ev, side, kbglass::NativeController(side, model, true));
    };
    const char *right = "{frame_controller}frame_controller_right";
    const char *left = "{frame_controller}frame_controller_left";
    assert(!kbglass::NativeController(1, right, false));
    assert(!kbglass::NativeController(0, right, true));
    for (int side : {0, 1}) {
        for (auto type : {VREvent_MouseMove, VREvent_MouseButtonDown, VREvent_MouseMove, VREvent_MouseButtonUp,
                          VREvent_FocusLeave})
            event(side, side ? right : left, type, 256);
    }
    assert(read() == "native\nnative\n");   // no second path for either controller's swipe

    const char *hand = "{ft_pointer}/rendermodels/ft_hand_right";
    event(1, hand, VREvent_MouseButtonDown, 128);
    ov.bend = 0;   // Full Keyboard flattens for forwarded input
    glass.Sync(false);
    assert(ov.glassBend == 0);
    event(1, hand, VREvent_MouseMove, 256);
    event(1, hand, VREvent_MouseButtonUp, 256);
    event(1, hand, VREvent_FocusLeave, 256);
    assert(read().find("right press 0.0000 0.0000 0.0000\nright move 0.2000 0.0000 0.0000\n"
                       "right up 0.2000 0.0000 0.0000\nright end\n") != std::string::npos);

    event(1, hand, VREvent_MouseButtonDown, 256);
    glass.Command("hold 1");
    assert(ov.glassWidth > ov.width);
    glass.Sync(true);
    const auto before = read();
    assert(!ov.visible && before.find("right end\ndashboard\n") != std::string::npos);
    glass.Sync(true);
    event(1, hand, VREvent_MouseButtonUp, 256);
    assert(read() == before);
    glass.Sync(false);
    assert(ov.visible && ov.glassWidth == ov.width);
    glass.Command("hide");
    glass.Sync(false);
    assert(!ov.visible);
    std::fclose(out);
}
