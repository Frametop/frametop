// quest::warp_crop's grid (track/questgeom.cpp): the fisheye model exact on a grid, bilinear between, must sample
// every crop pixel within 0.1 of a crop pixel of where the model puts it, on the Frame's side and upper cameras'
// lenses (their Kannala-Brandt intrinsics), for hands near and far, ahead of a camera and far off its axis.
// The image is a ramp (value = x, or y, mod 256), so a crop pixel's value says where it sampled.
//   build/questgeom-test
#include "../track/questgeom.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

static int failures = 0;
#define CHECK(c, ...)                                                                \
    do {                                                                             \
        if (!(c)) std::printf("FAIL %s:%d: ", __FILE__, __LINE__), std::printf(__VA_ARGS__), std::printf("\n"), ++failures; \
    } while (0)

namespace {

Camera lens(int w, int h, double fx, double fy, double cx, double cy, const double k[4]) {
    Camera c;
    c.name = "cam", c.width = w, c.height = h, c.fx = fx, c.fy = fy, c.cx = cx, c.cy = cy;
    for (int i = 0; i < 4; ++i) c.k[i] = k[i];
    for (int i = 0; i < 3; ++i) c.R[i][i] = 1;
    return c;
}

// the farthest any crop pixel sampled from where the model puts it (in crop pixels), over pixels inside the image
double worst_error(const Camera &cam, const quest::CropCamera &crop) {
    std::vector<uint8_t> ramp_x(size_t(cam.width) * cam.height), ramp_y(ramp_x.size());
    for (int y = 0; y < cam.height; ++y)
        for (int x = 0; x < cam.width; ++x) ramp_x[size_t(y) * cam.width + x] = uint8_t(x), ramp_y[size_t(y) * cam.width + x] = uint8_t(y);
    std::vector<float> u(quest::kCrop * quest::kCrop), v(u.size());
    quest::warp_crop(cam, crop, ramp_x.data(), cam.width, cam.height, cam.width, u.data());
    quest::warp_crop(cam, crop, ramp_y.data(), cam.width, cam.height, cam.width, v.data());
    const quest::Mat4 cam_from_eye = quest::head_from_camera(cam).inverse() * crop.world_to_eye.inverse();
    double worst = 0;
    int checked = 0;
    for (int y = 0; y < quest::kCrop; ++y)
        for (int x = 0; x < quest::kCrop; ++x) {
            const V3 p = cam_from_eye.rotate({(x - crop.c) / crop.f, (y - crop.c) / crop.f, 1.0});
            if (p[2] <= 0) continue;   // behind the camera: 0 in both
            const V2 at = cam.project_cam(p);
            if (!(at[0] >= 1 && at[1] >= 1 && at[0] < cam.width - 2 && at[1] < cam.height - 2)) continue;
            const double rx = std::fmod(at[0], 256.0), ry = std::fmod(at[1], 256.0);
            if (rx < 1 || rx >= 254 || ry < 1 || ry >= 254) continue;   // the ramp wraps there
            const double du = u[size_t(y * quest::kCrop + x)] * 255 - rx;
            const double dv = v[size_t(y * quest::kCrop + x)] * 255 - ry;
            // in crop pixels: the camera pixels one crop pixel spans here
            const V2 next = cam.project_cam(cam_from_eye.rotate({(x + 1 - crop.c) / crop.f, (y - crop.c) / crop.f, 1.0}));
            const double span = std::hypot(next[0] - at[0], next[1] - at[1]);
            worst = std::max(worst, std::hypot(du, dv) / span);
            ++checked;
        }
    CHECK(checked > quest::kCrop * quest::kCrop / 2, "only %d crop pixels inside the image", checked);
    return worst;
}

}  // namespace

int main() {
    const double side_k[4] = {0.033483896, -0.009085692, -0.003055892, -0.000213210};
    const Camera cams[] = {lens(1056, 1024, 329.577, 329.632, 525.230, 511.968, side_k),
                           lens(640, 480, 240.901, 240.901, 312.045, 240.000, side_k)};
    for (const Camera &cam : cams)
        for (double off_deg : {0.0, 30.0, 55.0, 70.0})
            for (double dist : {0.25, 0.6}) {
                // a hand-sized cloud of points DIST ahead of the camera, OFF_DEG off its axis
                const double a = off_deg * M_PI / 180;
                const V3 centre{dist * std::sin(a), 0.02, dist * std::cos(a)};
                std::vector<V3> pts;
                for (int i = 0; i < 21; ++i)
                    pts.push_back(centre + V3{0.08 * std::cos(i * 0.9), 0.09 * std::sin(i * 1.3), 0.03 * std::sin(i * 0.7)});
                quest::CropCamera crop;
                const bool made = quest::make_crop(cam, pts.data(), int(pts.size()), off_deg > 40, {0, 1, 0}, 1.0, crop);
                CHECK(made, "%dx%d: no crop at %.0f deg, %.2f m", cam.width, cam.height, off_deg, dist);
                if (!made) continue;
                const double e = worst_error(cam, crop);
                CHECK(e < 0.1, "%dx%d at %.0f deg, %.2f m: a crop pixel %.4f crop px from the model's", cam.width,
                      cam.height, off_deg, dist, e);
            }
    // procrustes: the turn and move that take a palm's points onto the same points turned and moved,
    // at every angle up to a half turn and past it (power iteration from the identity stuck at 180
    // degrees and was slow near it on a narrow palm, a hand turned round or rolled palm up)
    const std::vector<V3> palms[2] = {
        {{0, 0, 0}, {0.09, 0.02, 0.01}, {0.095, 0, 0}, {0.09, -0.02, 0}, {0.08, -0.04, -0.005}},
        {{0, 0, 0}, {0.09, 0.004, 0.002}, {0.095, 0, 0}, {0.09, -0.004, 0}, {0.08, -0.008, -0.001}}};
    const V3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0.3, -0.5, 0.81}};
    for (const auto &palm : palms)
        for (const V3 &axis0 : axes)
            for (double deg : {0.0, 90.0, 170.0, 178.0, 179.9, 180.0, 185.0, 270.0}) {
                const double n = std::sqrt(axis0[0] * axis0[0] + axis0[1] * axis0[1] + axis0[2] * axis0[2]);
                const double x = axis0[0] / n, y = axis0[1] / n, z = axis0[2] / n, th = deg * M_PI / 180;
                const double c = std::cos(th), sn = std::sin(th), t = 1 - c;
                const double R[3][3] = {{t * x * x + c, t * x * y - sn * z, t * x * z + sn * y},
                                        {t * x * y + sn * z, t * y * y + c, t * y * z - sn * x},
                                        {t * x * z - sn * y, t * y * z + sn * x, t * z * z + c}};
                std::vector<V3> moved;
                for (const V3 &p : palm)
                    moved.push_back(V3{R[0][0] * p[0] + R[0][1] * p[1] + R[0][2] * p[2] + 0.1,
                                       R[1][0] * p[0] + R[1][1] * p[1] + R[1][2] * p[2] - 0.2,
                                       R[2][0] * p[0] + R[2][1] * p[1] + R[2][2] * p[2] + 0.3});
                const quest::Mat4 m = quest::procrustes(palm.data(), moved.data(), int(palm.size()));
                double worst = 0;
                for (size_t i = 0; i < palm.size(); ++i) {
                    const V3 d = m.apply(palm[i]) - moved[i];
                    worst = std::max(worst, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
                }
                CHECK(worst < 1e-9, "procrustes %.1f deg about (%.2f %.2f %.2f): a point %.6f m off", deg, x, y, z, worst);
                CHECK(std::fabs(m.det3() - 1) < 1e-9, "procrustes %.1f deg: not a turn (det %.6f)", deg, m.det3());
            }
    // A wrong hand_model.json is refused, not thrown (an uncaught Json::LogicError ended ft-hands): JSON of the
    // wrong shape, and words where numbers go.
    char dir[] = "/tmp/questgeom-test-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr, "mkdtemp");
    for (const char *text : {"[1, 2, 3]", "{\"joint_rotation_axes\": 5}",
                             "{\"joint_rotation_axes\": [\"x\"], \"joint_rest_positions\": {}}"}) {
        const std::string path = std::string(dir) + "/hand_model.json";
        if (std::FILE *f = std::fopen(path.c_str(), "w")) std::fputs(text, f), std::fclose(f);
        quest::Skeleton sk;
        std::string err;
        bool loaded = true;
        try {
            loaded = sk.load(path, err);
        } catch (...) {
            CHECK(false, "Skeleton::load threw on %s", text);
        }
        CHECK(!loaded && !err.empty(), "Skeleton::load took %s", text);
        std::remove(path.c_str());
    }
    rmdir(dir);
    if (failures) return std::printf("%d failures\n", failures), 1;
    std::printf("questgeom: ok\n");
    return 0;
}
