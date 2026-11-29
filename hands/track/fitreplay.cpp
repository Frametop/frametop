// ft-fitreplay DUMP [--labels FILE]... [--skel NAME=VALUE]... [--glitch] [--seed N]
// Runs the skeleton fit over a recording's measurements again (a fit dump: ft-handreplay
// --fit-dump, track/fitdump.h) and reports the motion measures (track/moteval.h): the published
// pose against a reference, poses predicted 30, 60 and 100 ms ahead against where the hand then
// was, and how often the pose is one a hand can't make. A recording takes seconds, since no
// image is decoded and no model runs: for trying a change to the fit, its filter or the
// prediction on every recording at once.
//   --labels FILE: frame-hands' auto-labels for the recording, as the reference (without them:
//                  the measured landmarks smoothed both ways in time). Repeatable, for a recording
//                  labelled in cuts.
//   --skel NAME=VALUE: a skeleton setting, as ft-handreplay's.
//   --glitch:      also run with glitches put into the measurements (track/glitch.h) and report
//                  how much of each gets into the published pose. --seed N picks other glitches.
#include "fitdump.h"
#include "glitch.h"
#include "moteval.h"
#include "skeleton.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace {

// The fit over the dump's records in order, as the tracker ran it: one skeleton, a Fit per hand id.
void run(const fitdump::File &dump, const skel::Params &params, glitch::Injector *inj, moteval::Eval &eval) {
    skel::Skeleton sk(params);
    std::map<int, skel::Fit> fits;
    for (const fitdump::Rec &r : dump.recs) {
        const skel::Obs o = inj ? inj->next(r) : r.obs;
        skel::Fit &f = fits[r.id];
        sk.update(f, o);
        eval.add(r.id, o, f, dump);
    }
}

}   // namespace

int main(int argc, char **argv) {
    std::string path;
    std::vector<std::string> labels;
    skel::Params params;
    bool glitches = false;
    unsigned seed = 1;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const bool more = i + 1 < argc;
        if (a == "--labels" && more) labels.push_back(argv[++i]);
        else if (a == "--glitch") glitches = true;
        else if (a == "--seed" && more) seed = unsigned(std::atoi(argv[++i]));
        else if (a == "--skel" && more) {
            const std::string kv = argv[++i];
            const size_t eq = kv.find('=');
            if (eq == std::string::npos || !skel::set_param(params, kv.substr(0, eq), std::atof(kv.c_str() + eq + 1)))
                return std::fprintf(stderr, "--skel NAME=VALUE: %s?\n", kv.c_str()), 1;
        } else if (a[0] != '-' && path.empty()) path = a;
        else return std::fprintf(stderr, "usage: ft-fitreplay DUMP [--labels FILE] [--skel NAME=VALUE]... [--glitch] [--seed N]\n"), 1;
    }
    if (path.empty()) return std::fprintf(stderr, "usage: ft-fitreplay DUMP [--labels FILE] [--skel NAME=VALUE]... [--glitch] [--seed N]\n"), 1;
    fitdump::File dump;
    std::string err;
    if (!dump.load(path, err)) return std::fprintf(stderr, "%s: %s\n", path.c_str(), err.c_str()), 1;

    moteval::Eval eval;
    for (const std::string &l : labels)
        if (!eval.load_labels(l, dump)) return std::fprintf(stderr, "%s: can't read it\n", l.c_str()), 1;
    run(dump, params, nullptr, eval);
    eval.self_reference();
    std::printf("%s: %zu records\n", path.c_str(), dump.recs.size());
    eval.report({{"hold", moteval::predict_hold}, {"palm", moteval::predict_palm}});
    if (glitches) {
        glitch::Injector inj(seed);
        moteval::Eval dirty;
        run(dump, params, &inj, dirty);
        glitch::report(eval.samples, dirty.samples, inj);
    }
    return 0;
}
