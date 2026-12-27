// The hand ray's shoulder, moved by the hand instead of the head (hands/include/fh_shoulder.h), on
// its own and in the ray (fh_ray.h).
#include "hands/include/fh_ray.h"

#include <cstdio>

using namespace fhray;

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

constexpr double kFrame = 1 / 60.0, kTravel = 0.2, kSettle = 4;
const V3 kHand{0.2, 1.3, -0.45}, kShoulder{0.17, 1.37, 0.08};
static double turned(V3 a, V3 b) { return std::fabs(WrapPi(YawOf(a) - YawOf(b))) / kDeg; }

int main() {
    {
        // A still hand, the head turning back and forth: the model's shoulder swings 5 cm, twice a second.
        HandLedShoulder s;
        double most = 0, model = 0;
        const V3 aim = kHand - kShoulder;
        for (double t = 0; t < 3; t += kFrame) {
            const V3 m = kShoulder + V3{0.05 * std::sin(t * 4 * M_PI), 0, 0};
            const V3 at = s.Update(t, kHand + V3{0.001 * std::sin(t * 90), 0, 0}, m, kTravel, kSettle, false);
            most = std::max(most, turned(kHand - at, aim)), model = std::max(model, turned(kHand - m, aim));
        }
        check("a still hand's ray stays put while the head swings the shoulder", most < 1 && model > 5);
    }
    {
        // Walking a metre a second for 2 s: the hand and the model together.
        HandLedShoulder s;
        double most = 0;
        for (double t = 0; t < 2; t += kFrame) {
            const V3 go = V3{0.7, 0, -0.7} * t;
            most = std::max(most, Len(s.Update(t, kHand + go, kShoulder + go, kTravel, kSettle, false) - (kShoulder + go)));
        }
        check("walking takes the shoulder along", most < 0.05);
    }
    {
        // Turning 90 degrees in a chair in 1 s, about the head.
        HandLedShoulder s;
        double most = 0;
        for (double t = 0; t < 2; t += kFrame) {
            const double a = std::min(t, 1.0) * M_PI / 2;
            const V3 k = TurnYaw(kHand, a), m = TurnYaw(kShoulder, a);
            most = std::max(most, turned(k - s.Update(t, k, m, kTravel, kSettle, false), k - m));
        }
        check("turning in a chair takes it along", most < 6);
    }
    {
        // The model 6 cm off after a turn: reaching 40 cm brings the shoulder to it, and so does time.
        HandLedShoulder s;
        s.Update(0, kHand, kShoulder, kTravel, kSettle, false);
        const V3 m = kShoulder + V3{0.06, 0, 0};
        double t = kFrame;
        V3 at = s.Update(t, kHand, m, kTravel, kSettle, false);
        check("off by the head's move at first", Len(at - m) > 0.055);
        for (int i = 1; i <= 24; ++i) at = s.Update(t += kFrame, kHand + V3{0, 0.40 * i / 24, 0}, m, kTravel, kSettle, false);
        check("a reach brings it to the model's", Len(at - m) < 0.015);
        s.Reset();
        s.Update(0, kHand, kShoulder, kTravel, kSettle, false);
        for (t = kFrame; t < 12; t += kFrame) at = s.Update(t, kHand, m, kTravel, kSettle, false);
        check("and so does time, the hand still", Len(at - m) < 0.005);
        at = s.Update(t += kFrame, kHand, kShoulder + V3{0, 0, 1}, kTravel, kSettle, false);
        check("never more than the leash off", Len(at - (kShoulder + V3{0, 0, 1})) < HandLedShoulder::kLeash + 1e-9);
        at = s.Update(t + 1, kHand, kShoulder, kTravel, kSettle, false);
        check("after a gap it starts at the model's", Len(at - kShoulder) < 1e-9);
    }
    {
        // In the ray: a tap while the head turns, and no slide once it's let go.
        const auto run = [](double travel) {
            Params p;
            p.shoulderTravel = travel;
            p.raisedShow = p.forwardShow = 0;   // (as the pointer helper has them)
            Body body(p);
            HandRay ray(1, p);
            V3 first;
            double most = 0;
            bool shown = true;
            for (double t = 0; t < 2.5; t += kFrame) {
                const double yaw = t > 0.6 ? std::min((t - 0.6) * 60, 25.0) * kDeg : 0;   // the head, turning left
                const V3 head = V3{0, 1.6, 0} + V3{-0.06, 0, 0} * (yaw / (25 * kDeg));
                body.Update(t, head, Dir(yaw, 0));
                HandFrame f;
                f.t = t, f.stereo = true, f.knuckle = kHand, f.wrist = kHand + V3{0, 0, 0.08};
                f.palmNormal = {0, 0, -1}, f.gap = 0.02, f.curl = 1.9;
                ray.Hold(t > 0.6 && t < 0.8, t);
                ray.Frame(body, f, true);
                shown = shown && (t < 0.3 || ray.Shown());
                if (t < 0.6) first = ray.At(t).dir;
                else most = std::max(most, turned(ray.At(t).dir, first));
            }
            check("(its laser is up)", shown);
            return most;
        };
        const double led = run(0.2), old = run(0);
        std::printf("      a tap with the head turning: the ray turned %.1f deg, %.1f with the model's shoulder\n", led, old);
        check("a tap leaves the ray where it was, also after it", led < 4 && old > 1.8 * led);
    }
    return failed != 0;
}
