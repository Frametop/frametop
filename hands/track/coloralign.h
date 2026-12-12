// Where XRService finds the Arcturus colour cameras really are, against the headset's own cameras.
//
// The module's EEPROM places its cameras on a nominal headset (its "cad" frame: load_color_calibration),
// and nothing measures how the module sits on this one. XRService does, while Room View runs in colour,
// and keeps what it found in ~/.config/openvr/config/cv/xrservice/colorPassthroughCalibrationHistory.json:
// per module (its serial, the EEPROM's metadata.device_serial), the newest last,
//   recentHistoryFrontCams[].frontCam0FromPassthroughCam0Extrinsics: slam_right <- passthrough_right
//   recentHistoryStereo[].passthroughCam0FromPassthroughCam1Extrinsics: passthrough_right <- passthrough_left
// each [x, y, z (m), qx, qy, qz, qw]. Matched 2026-12-08 against this headset's files: the same
// positions as the EEPROM's to 0.1 mm, turned 1.9 degrees (the front pair) and 0.3 (the stereo), as
// XRService's log says ("FrontCam Alignment: 1.77"). The hands drawn from the colour cameras sat that
// far off the real ones, about a centimetre at arm's length (user, 2026-12-08: the colour "doesn't seem
// to line up as well as black and white").
//
// No file I/O here: hands/tests/coloralign_test.cpp hands it made-up histories.
#pragma once

#include <json/json.h>

#include <cmath>
#include <string>

namespace coloralign {

inline const char *kHistory = "/.config/openvr/config/cv/xrservice/colorPassthroughCalibrationHistory.json";   // under $HOME

// One entry's [x, y, z, qx, qy, qz, qw] as a 4x4 rigid transform (A_from_B). False: not seven
// finite numbers, or not a unit quaternion.
inline bool Transform(const Json::Value &e, double T[4][4]) {
    if (!e.isArray() || e.size() != 7) return false;
    double v[7];
    for (Json::ArrayIndex i = 0; i < 7; ++i) {
        if (!e[i].isNumeric()) return false;
        v[i] = e[i].asDouble();
        if (!std::isfinite(v[i])) return false;
    }
    const double x = v[3], y = v[4], z = v[5], w = v[6], n = x * x + y * y + z * z + w * w;
    if (std::fabs(n - 1) > 1e-3) return false;
    const double R[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
                            {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
                            {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) T[i][j] = R[i][j];
        T[i][3] = v[i];
        T[3][i] = 0;
    }
    T[3][3] = 1;
    return true;
}

// The newest alignment XRService keeps for the module `serial`: slam_right <- passthrough_right
// (front) and passthrough_right <- passthrough_left (stereo). False: none for it, or one unreadable.
inline bool Parse(const Json::Value &history, const std::string &serial, double front[4][4], double stereo[4][4]) {
    if (serial.empty() || !history.isObject() || !history["devices"].isArray()) return false;
    for (const Json::Value &d : history["devices"]) {
        if (!d.isObject() || !d["serialNumber"].isString() || d["serialNumber"].asString() != serial) continue;
        const Json::Value &f = d["recentHistoryFrontCams"], &s = d["recentHistoryStereo"];
        if (!f.isArray() || !s.isArray() || f.empty() || s.empty()) return false;
        const auto &a = f[f.size() - 1], &b = s[s.size() - 1];
        return a.isObject() && b.isObject() && Transform(a["frontCam0FromPassthroughCam0Extrinsics"], front) &&
               Transform(b["passthroughCam0FromPassthroughCam1Extrinsics"], stereo);
    }
    return false;
}

}  // namespace coloralign
