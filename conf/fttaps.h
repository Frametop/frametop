// Finger tap distances: how close a fingertip comes to the thumb's tip before a tap registers (press),
// and how far it opens again before the tap lets go (release), for each finger, from frametop.conf:
//
//   HANDS_TAP_INDEX_PRESS=0.022     HANDS_TAP_INDEX_RELEASE=0.040     (metres)
//   HANDS_TAP_MIDDLE_PRESS, HANDS_TAP_MIDDLE_RELEASE, HANDS_TAP_RING_..., HANDS_TAP_LITTLE_...
//
// User, 2026-12-11: "make it so that the tap register and release distance is configurable. This
// should be for any finger tap config." Two detectors read them: the SteamVR hand controllers' chords
// (pointer/driver/hands/chords.h, every finger) and ft-hands' pinches (hands/track/pinch.h, the
// index and middle), each within a second of a change. A finger with no setting keeps each one's own
// default. Frametop Settings' Hands page writes them (input-settings/tap_distances.py, which has the
// same keys and limits).
#pragma once

#include "ft_conf.h"

#include <algorithm>
#include <map>
#include <string>

namespace ft_taps {

constexpr int kFingers = 4;   // index, middle, ring, little
inline const char *const kFingerKey[kFingers] = {"INDEX", "MIDDLE", "RING", "LITTLE"};
inline const char *const kFingerName[kFingers] = {"index", "middle", "ring", "little"};

// The limits, m. A release always sits at least kGap past its press, so a tap can't flicker.
constexpr double kPressMin = 0.008, kPressMax = 0.040, kReleaseMax = 0.080, kGap = 0.004;

struct Distances {
    double press = 0, release = 0;
    bool operator==(const Distances &o) const { return press == o.press && release == o.release; }
    bool operator!=(const Distances &o) const { return !(*this == o); }
};

inline std::string Key(int finger, bool release)
{
    return std::string("HANDS_TAP_") + kFingerKey[finger] + (release ? "_RELEASE" : "_PRESS");
}

// The press and release kept within the limits, the release at least kGap past the press.
inline Distances Clamp(Distances d)
{
    d.press = std::clamp(d.press, kPressMin, kPressMax);
    d.release = std::clamp(d.release, d.press + kGap, kReleaseMax);
    return d;
}

// finger's distances from conf (a frametop.conf read by ft_conf::Read), def where a key is unset.
inline Distances Read(const std::map<std::string, std::string> &conf, int finger, Distances def)
{
    Distances d{ft_conf::Double(conf, Key(finger, false).c_str(), def.press),
                ft_conf::Double(conf, Key(finger, true).c_str(), def.release)};
    return Clamp(d);
}

}  // namespace ft_taps
