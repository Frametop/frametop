// The colour lens fit's session in ft-handview (handlensfit.h has the fit itself): what each colour
// lens has learned (lensfit::Lenses), turned into samples from the camera hands' feed
// (handcamerafeed.h, which calls Measure on a sampled frame), the live `camera lensfit` command,
// the status line, and the applied corrections kept in their file (handlensfitfile.h) as angles
// per camera name. The feed reads frames and draws; this keeps what's learned and where it's kept.
//
// No GPU or SteamVR calls (tests/handview_test.cpp, tests/handlensfit-test.cpp).
#pragma once

#include "handlensfitfile.h"
#include "handregistration.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace handcamera {

struct LensFit {
    lensfit::Lenses lenses;
    std::string file = lensfit::FilePath();

    // `camera lensfit off|measure|apply|reset|state`. False: not one of those. `forgot` says reset
    // ran, so the caller drops what it holds about the lenses too.
    bool Command(const char *word, const std::vector<Cam> &cams, const std::string &serial, std::string &reply,
                 bool *forgot = nullptr) {
        lensfit::Mode m;
        if (!std::strcmp(word, "state")) return reply = "ok " + Line(cams), true;
        if (!std::strcmp(word, "reset")) {
            // (another module's corrections stay: they aren't this one's to forget; and before the
            // colour module is known, which one's they are can't be told, so nothing is forgotten)
            const std::string module = lensfit::ModuleOf(file);
            if (serial.empty() && !module.empty()) return reply = "error the colour module isn't known yet", true;
            lenses.Reset();
            if (forgot) *forgot = true;
            reply = module != serial || lensfit::WriteFile(file, serial, {}) ? "ok" : "error can't remove " + file;
            return true;
        }
        if (!lensfit::ParseMode(word, &m)) return false;
        lenses.mode = m;
        return reply = "ok", true;
    }

    std::string Line(const std::vector<Cam> &cams) const {
        std::vector<std::string> names;
        for (const Cam &c : cams) names.push_back(c.name);
        return lensfit::Line(lenses, names);
    }

    // A sampled frame's measurement of colour lens rgb against tracking camera ir: a sample where
    // the palm is in the lens's picture and how far off, kept (and logged at most once a minute,
    // or when a fit changes what's applied).
    void Measure(int rgb, int ir, const ColourMatch &m, const Mat &head, const handcut::Hand &h, int64_t now,
                 const std::vector<Cam> &cams, const std::string &serial) {
        if (!(m.strength > 0) || rgb < 0) return;
        const Cam &lens = cams[size_t(rgb)];
        const Spot palm = See(lens, head, h.p[9]);
        if (!palm.ok) return;
        lensfit::Sample s;
        s.offset = m.offset, s.strength = m.strength;
        s.u = palm.x / lens.cal.width, s.v = palm.y / lens.cal.height;
        s.depth = norm(RoomToHead(head, h.p[9]));
        const double t = std::tan(lensfit::kMaxDeg * M_PI / 180);
        const int did = lenses.Add(rgb, ir, s, {lens.cal.fx * t, lens.cal.fy * t});
        if (did & lensfit::Lenses::kChanged) Save(cams, serial);
        if (did && (did & lensfit::Lenses::kChanged || now - loggedAt >= 60'000'000'000)) {
            loggedAt = now;
            std::printf("handview: %s\n", Line(cams).c_str());
        }
    }

    // The applied corrections from the file, once the colour lenses are known.
    void Load(const std::vector<Cam> &cams, const std::string &serial) {
        int n = 0;
        for (const lensfit::Saved &s : lensfit::ReadFile(file, serial)) {
            const int rgb = Index(cams, s.rgb), ir = Index(cams, s.ir);
            if (rgb < 0 || ir < 0 || !cams[size_t(rgb)].colour || cams[size_t(ir)].colour) continue;
            const Camera &c = cams[size_t(rgb)].cal;
            lenses.Restore(rgb, ir, {s.angle[0] * c.fx, s.angle[1] * c.fy}, s.hasPrevious,
                           {s.previous[0] * c.fx, s.previous[1] * c.fy});
            ++n;
        }
        if (n) std::printf("handview: camera hands: %d colour lens corrections from %s (used with lensfit apply)\n", n, file.c_str());
    }

    // XRService moved a lens and what was learned moved with it (Lenses::Rebase): the applied
    // corrections, kept as angles against the calibration, are written again for the new one.
    void Rebased(const std::vector<Cam> &cams, const std::string &serial) const {
        for (const auto &[key, p] : lenses.pairs())
            if (p.hasApplied) return Save(cams, serial);
    }

private:
    int64_t loggedAt = INT64_MIN / 2;

    static int Index(const std::vector<Cam> &cams, const std::string &name) {
        for (size_t i = 0; i < cams.size(); ++i)
            if (cams[i].name == name) return int(i);
        return -1;
    }

    void Save(const std::vector<Cam> &cams, const std::string &serial) const {
        std::vector<lensfit::Saved> out;
        for (const auto &[key, p] : lenses.pairs()) {
            if (!p.hasApplied) continue;
            const Camera &c = cams[size_t(key.first)].cal;
            lensfit::Saved s;
            s.rgb = cams[size_t(key.first)].name, s.ir = cams[size_t(key.second)].name;
            s.angle = {p.applied[0] / c.fx, p.applied[1] / c.fy};
            s.hasPrevious = p.hasPrevious;
            s.previous = {p.previous[0] / c.fx, p.previous[1] / c.fy};
            out.push_back(s);
        }
        if (!lensfit::WriteFile(file, serial, out))
            std::fprintf(stderr, "handview: camera hands: couldn't write %s\n", file.c_str());
    }
};

}  // namespace handcamera
