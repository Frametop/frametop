// Kannala-Brandt fisheye model with 4 coefficients ("kb" / "KB4" in Valve's calibration, the same model as OpenCV's
// fisheye and Monado's t_camera_models "fisheye"). Camera frame: x right, y down, z forward (OpenCV).
// Pixel convention: integer coordinates are pixel centers (Valve's file says "pixel_coordinates_convention": "integer").
#pragma once
#include <cmath>

#include "fht/math.h"

namespace fht {

struct KB4 {
    double fx = 0, fy = 0, cx = 0, cy = 0;
    double k[4] = {0, 0, 0, 0};

    bool valid() const { return fx > 0 && fy > 0; }

    // theta (angle off the optical axis) -> distorted radius in normalized units.
    double distort(double th) const {
        double t2 = th * th;
        return th * (1 + t2 * (k[0] + t2 * (k[1] + t2 * (k[2] + t2 * k[3]))));
    }

    // 3D point in the camera frame -> pixel. Returns false for points with no valid projection.
    bool project(Vec3 p, double& u, double& v) const {
        double x = p.x, y = p.y, z = p.z;
        double r = std::sqrt(x * x + y * y);
        double th = std::atan2(r, z);
        if (th > 1.75) return false;  // > ~100 degrees off axis: beyond any lens here
        double d = distort(th);
        double s = r > 1e-12 ? d / r : 1.0 / (z > 0 ? z : 1e-12);
        u = fx * x * s + cx;
        v = fy * y * s + cy;
        return true;
    }

    // Pixel -> unit ray in the camera frame (Newton on theta).
    Vec3 unproject(double u, double v) const {
        double mx = (u - cx) / fx, my = (v - cy) / fy;
        double rd = std::sqrt(mx * mx + my * my);
        if (rd < 1e-12) return {0, 0, 1};
        double th = rd;
        for (int i = 0; i < 12; ++i) {
            double t2 = th * th;
            double f = distort(th) - rd;
            double df = 1 + t2 * (3 * k[0] + t2 * (5 * k[1] + t2 * (7 * k[2] + t2 * 9 * k[3])));
            if (std::fabs(df) < 1e-12) break;
            double step = f / df;
            th -= step;
            if (std::fabs(step) < 1e-12) break;
        }
        double s = std::sin(th) / rd;
        return {static_cast<float>(mx * s), static_cast<float>(my * s), static_cast<float>(std::cos(th))};
    }
};

}  // namespace fht
