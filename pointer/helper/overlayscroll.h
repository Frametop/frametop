// Standalone HelioGlass owns its overlays. Unlike a Frametop app panel, it can only
// receive the laser's scroll through SteamVR. Drive the stick by the drag's velocity
// and decaying fling, and let go immediately if the laser moves to another display.
#pragma once

#include "../../screens/handscroll.h"

#include <string>

namespace pinchscroll {

class Overlay {
public:
    bool Begin(const std::string &key) {
        if (key.rfind("app.helioglass.display.", 0) != 0) return false;
        target_ = key;
        scroll_.Stop();
        return true;
    }
    void Move(double x, double y, double rate, double now) {
        if (Active()) scroll_.Word(1, x, y, rate, now);
    }
    void End() { scroll_.End(1); }
    bool Active() const { return !target_.empty(); }

    // Return a stick update only on change, including the last neutral position.
    bool Step(const std::string &key, double now, double &x, double &y) {
        if (!Active()) return false;
        const double dt = now - last_;
        last_ = now;
        double dx, dy;
        x = y = 0;
        if (target_ != key) scroll_.Stop();
        // SteamVR adds up time at deflection, 20 wheel steps/s at full stick.
        // Cap the speed instead of queuing steps past the point the hand stops.
        if (scroll_.Take(now, &dx, &dy) && dt > 0) {
            auto axis = [dt](double steps) {
                return std::round(std::clamp(steps / (20 * dt), -1.0, 1.0) * 20) / 20;
            };
            x = axis(dx);
            y = axis(-dy);  // wheel down is stick down
        }
        if (!scroll_.Held() && !scroll_.Flinging()) target_.clear();
        if (x == x_ && y == y_) return false;
        x_ = x;
        y_ = y;
        return true;
    }

private:
    handscroll::Scroll scroll_;
    std::string target_;
    double last_ = 0, x_ = 0, y_ = 0;
};

}  // namespace pinchscroll
