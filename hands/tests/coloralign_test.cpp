// XRService's colour camera alignment (hands/track/coloralign.h) from made-up histories: the newest
// entry for the module's serial, as A_from_B with the quaternion last (x, y, z, w), and nothing from
// a history that has none for it or one unreadable.
#include "../track/coloralign.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace {

int failures = 0;
void Check(bool ok, const char *what) {
    if (!ok) std::printf("FAILED: %s\n", what), ++failures;
}
bool Near(double a, double b) { return std::fabs(a - b) <= 1e-9; }

Json::Value Entry(double x, double y, double z, double qx, double qy, double qz, double qw) {
    Json::Value e(Json::arrayValue);
    for (double v : {x, y, z, qx, qy, qz, qw}) e.append(v);
    return e;
}

Json::Value History(const std::string &serial, double turn) {
    Json::Value d, h;
    d["serialNumber"] = serial;
    // an older entry, then the newest: a turn about +z by `turn` radians, 3 cm along +y
    Json::Value old, now, st;
    old["frontCam0FromPassthroughCam0Extrinsics"] = Entry(9, 9, 9, 0, 0, 0, 1);
    now["frontCam0FromPassthroughCam0Extrinsics"] = Entry(0, 0.03, 0, 0, 0, std::sin(turn / 2), std::cos(turn / 2));
    d["recentHistoryFrontCams"].append(old);
    d["recentHistoryFrontCams"].append(now);
    st["passthroughCam0FromPassthroughCam1Extrinsics"] = Entry(0, 0.064, 0, 0, 0, 0, 1);
    d["recentHistoryStereo"].append(st);
    h["devices"].append(d);
    return h;
}

}  // namespace

int main() {
    double f[4][4], s[4][4];
    const double t = M_PI / 2;
    Check(coloralign::Parse(History("AV1", t), "AV1", f, s), "the module's alignment is read");
    // +x turned to +y: the newest entry, not the older one
    Check(Near(f[0][0], 0) && Near(f[1][0], 1) && Near(f[0][1], -1) && Near(f[2][2], 1), "the newest front rotation, quaternion x y z w");
    Check(Near(f[0][3], 0) && Near(f[1][3], 0.03) && Near(f[2][3], 0) && Near(f[3][3], 1), "the front translation, metres");
    Check(Near(s[1][3], 0.064) && Near(s[0][0], 1), "the stereo pair");
    Check(!coloralign::Parse(History("AV1", t), "AV2", f, s), "another module's: nothing");
    Check(!coloralign::Parse(History("AV1", t), "", f, s), "no serial: nothing");
    Json::Value bad = History("AV1", t);
    bad["devices"][0]["recentHistoryFrontCams"][1]["frontCam0FromPassthroughCam0Extrinsics"] = Entry(0, 0, 0, 0, 0, 0, 2);
    Check(!coloralign::Parse(bad, "AV1", f, s), "not a unit quaternion: nothing");
    bad = History("AV1", t);
    bad["devices"][0]["recentHistoryStereo"] = Json::Value(Json::arrayValue);
    Check(!coloralign::Parse(bad, "AV1", f, s), "no stereo entry: nothing");
    Check(!coloralign::Parse(Json::Value("x"), "AV1", f, s), "not a history: nothing");
    if (failures) return 1;
    std::printf("coloralign: ok\n");
    return 0;
}
