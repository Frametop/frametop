// ft-hands: hands in 3D from ft-camd's ring, published for Frametop's ft-screens (the hand
// cutouts), and pinches and grips for the pointer. It started as a port of frame-hands'
// Python prototype: the same scheduling, with the models on a few threads.
//
//   ft-hands [--seconds N] [--threads N] [--int8] [--status S] [--models DIR] [--nice N]
//            [--no-publish] [--no-gestures] [--record DIR] [--sides auto|0|1] [--cams auto|mono|color|all] ...
//            (--help lists them all)
//
// Parked (hand interaction in VR games): while run_dir/park exists (/run/user/UID/frametop-hands/park;
// the input relay makes it when Frametop pauses for a game and removes it when the dashboard opens or
// Frametop resumes), ft-hands processes no frames: the models stay loaded, the hands file says no
// hands, and a gesture down ends, as lost. It writes "0" to run_dir/hands-want every second, so
// ft-camd stops copying the mono cameras' frames meanwhile (it copies again 3 s after the last
// write). Unparked, it tracks again from a palm search (about 200 ms). Not while recording.
// Nor while run_dir/needed is fresh (under 3 s old): the hand recorder touches it every second while it
// records, and a parked tracker would starve its recording of the mono frames. track/park.h has the rules.
// The testbench (testbench/, a development tool that never ships) parks it the same way while it
// publishes fake hands: through $XDG_RUNTIME_DIR/frametop-testbench/hands, which it touches every
// second. One older than 3 s doesn't count, so a crashed testbench lets go by itself.
// Another hand tracker takes the files over the same way, through run_dir/held, which it touches
// every second while it publishes (include/fh_hands.md, "Producers"). ft-hands parks then (not
// while recording, as above) but leaves hands-want alone, so ft-camd keeps copying frames for it.
//
// Calibration: run_dir/calib (include/fh_calib.h) holds the cameras it tracks with, each with the
// ring camera its images come from, for other readers of the ring. Written at start and whenever
// the side cameras are exchanged.
//
// --no-gestures: hands for the cutouts only. No pinch or grip detection, so nothing reaches
// the pointer and a closing hand doesn't raise the rate; the gestures file is removed.
//
// Which cameras (--cams, HANDS_CAMERAS): the four mono IR cameras light the hands with their
// own IR and track well in dim rooms, but in bright light (a sunny room, a window behind the
// hands) they expose for the room and the hands come out dark. The two Arcturus colour
// cameras (the passthrough pair, forward-facing, 145 degrees) are the other way round: dark
// and grainy in a dim room, clear in a lit one. mono (the default) tracks with the four alone.
// auto picks by how bright the colour cameras' frames are: at HANDS_BRIGHT_ON (mean luma) or
// over for 2 s, it tracks with HANDS_BRIGHT (all: every camera, so hands low at the sides stay
// in the side cameras; or color); under HANDS_BRIGHT_OFF for 2 s, with the mono cameras again.
// ft-camd copies the colour cameras' frames only as often as it's asked
// (/run/user/UID/frametop-hands/color-fps): 2 a second, enough to tell the light, and 30 while
// tracking with them. The colour frames' capture times are on their
// own clock, so they're placed on the mono cameras' by when they were dequeued, less the
// mono cameras' measured delay.
//
// Which side camera is which (--sides, HANDS_SWAP_SIDES): the names come from XRService's log
// (cameras_from_xrservice_log) and ft-camd matches each camera's buffers exactly (VIDIOC_QUERYBUF),
// so they should be right; before 2026-10-05 they were often swapped. auto (the default) still
// tells from the hands it tracks (track/sides.h): once it's sure, it exchanges the two
// cameras if they're backwards (the tracked views move with their images), and checks once
// more. 0 and 1 force the naming (1: exchanged; --swap-sides is --sides 1); it still checks,
// and if the hands disagree it warns and publishes what the hands say as the truth ("swapped"),
// so recordings are labelled right while tracking keeps the forced names. The decision is published in /run/user/UID/frametop-hands/sides.json (see
// write_sides below) and, for recordings, in DIR/sides.json. --record-only can't tell (it tracks
// nothing): under auto it records the ring's names as they are.
//
// Settings in ~/.config/frametop.conf (FT_<name> in the environment overrides them, and
// options override both): HANDS_SWAP_SIDES (auto, 0 or 1), HANDS_CPUS (as --cpus),
// HANDS_CAMERAS, HANDS_BRIGHT, HANDS_BRIGHT_ON, HANDS_BRIGHT_OFF, HANDS_COLOR_LEFT (which
// colour camera is passthrough_left: color_video0 or color_video3), HANDS_COLOR_CROP
// (none, or subtract: tools/check_color.py tells both), HANDS_MISREAD_GUARD (0 or 1: the
// tracker's guards for fine-tuned landmark models, Tracker::set_misread_guard), HANDS_MODEL (latest,
// stock, or a version's name: models/catalog.py), HANDS_MODELS (as --models: a folder with palm.ncnn.*
// and hand.ncnn.*, used instead of HANDS_MODEL), HANDS_NPU (as --npu: ft-npud's folder, /run/ft-npud unless set, found at /run/host/run/ft-npud from the container: landmarks
// from the NPU student, the CPU model whenever the daemon is missing or fails; an absolute path: its folder; 0 or any other word: the CPU models only; track/npulandmarks.h,
// npu_dir_setting in track/npuserver.h; Frametop Settings' Hands page switches it, hands/handsnpu.py), HANDS_NPU_DET
// (1, as --npu-det: the side cameras' palm search on the NPU detector too; track/npudetector.h), HANDS_REACQUIRE (seconds
// the palm search aims at a lost hand, 0 off: Tracker::set_reacquire), HANDS_PAIR_SIDES (0 or 1: two
// hands are one left and one right, Tracker::set_pair_sides), HANDS_PINCH_DIP (0 or 1: pinches also
// begin on a sharp dip of the thumb-index distance, PinchParams::dip), HANDS_PINCH_FIST_CURL (1.2; 0 off:
// no pinch begins while the index and middle are curled under this, PinchParams::fist_curl),
// HANDS_PINCH_EARLY (seconds, 0 off: a pinch begins that long before closing fingers meet, PinchParams::early),
// HANDS_UPPER_SLACK_MS (5; 0: the side pair alone: how far from the side pair's frames an out-of-step upper
// camera's frame may be and still join a set, track/frameset.h).
// Research only: HANDS_QUEST (a folder with Meta's Quest hand model, track/questhands.h) sets each hand's points
// with that model after Frametop's own models find the hand; HANDS_QUEST_INT8 (1, or 0 for the float files),
// HANDS_QUEST_THREADS (2), HANDS_QUEST_ORT (libonnxruntime.so; the image's own unless set), HANDS_QUEST_FILTER (1:
// the hands it leads smoothed in its own terms, track/questfilter.h; 0: as the landmark model's), HANDS_QUEST_ONE_VIEW
// (0; 1: each hand one view a step, its two best cameras in turn, QuestSettings::one_view). HANDS_ENGINE=quest:
// that model also leads the hands it's sure of (Tracker::set_quest), its folder ~/.local/share/frametop-research/
// quest3 unless HANDS_QUEST names one, and only its hands are published; HANDS_QUEST_FALLBACK=1 also publishes the
// ones it doesn't have, from Frametop's models (Tracker::set_quest_fallback). Its backbone runs on the NPU when ft-npud serves it (npu/install.sh install
// --quest, track/questfeatures.h), else the whole model on the CPU.
//
// Flags (track/flagbuf.h; HANDS_FLAG_BUFFER, default 1): ft-hands keeps the last HANDS_FLAG_SECONDS
// (12) of hand crops and its output in RAM (at most HANDS_FLAG_MB, 80, of crops HANDS_FLAG_CROP, 224
// px, a side), and `ft-handsctl flag [note]` writes them and the next 2 s to a folder for frame-hands'
// offline tools. The request is run_dir/flag (key=value lines: dir, note, said_unix, flag_unix),
// checked 4 times a second and removed when taken; the folder's manifest.json is written last.
#include "../../conf/ft_conf.h"
#include "../include/fh_shm.hpp"
#include "../include/fh_verdicts.h"
#include "calibfile.h"
#include "cpus.h"
#include "flagbuf.h"
#include "frameset.h"
#include "io.h"
#include "npudetector.h"
#include "npulandmarks.h"
#include "npuserver.h"
#include "park.h"
#include "pidfile.h"
#include "pinch.h"
#include "pubgate.h"
#include "questfeatures.h"
#include "questhands.h"
#include "record.h"
#include "sides.h"

#include <sched.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <memory>

#include <csignal>
#include <cstdlib>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <optional>
#include <thread>
#include <utility>

namespace {

volatile std::sig_atomic_t g_stop = 0, g_record = 0;
constexpr double kProfileSaveS = 300;   // the hand profile is written this often while it changes
constexpr double kGuestCheckS = 10;     // how often a session checks whether its hands match the saved profile

// Which calibrated camera each video device carries. XRService names each tracking camera's
// sensor subdev once per instance ("Found camera 'slam_left': interface=msm_csiphy0
// v4l_subdev=/dev/v4l-subdev30 ...") and logs the device and subdev each index opened at every
// camera start ("TrackingCameraInit: index: 0. video device: /dev/video9. v4l subdevice:
// /dev/v4l-subdev31"). The index is only the order it opens them in: on every start logged since
// 2026-10-04, index 0 was slam_right. So the subdev names the device; a log without "Found
// camera" lines falls back to the index order (slam_left, slam_right, upper_left, upper_right).
// The devices depend on the colour module: with it, the side cameras are on vfe3 (slam_right)
// and vfe4 (slam_left) and the upper pair on vfe2; without it, XRService runs the side cameras
// through the ISP on vfe0 and vfe1, and the upper pair on vfe3 and vfe4. So the running
// XRService's log decides; when it can't be read, the capture pipes as they are with the module.
// {} if the log has no cameras.
std::map<int, std::string> cameras_from_xrservice_log() {
    static const char *const names[] = {"slam_left", "slam_right", "upper_left", "upper_right"};
    const char *home = std::getenv("HOME");
    std::ifstream in(std::string(home ? home : "") + "/.local/share/Steam/logs/xrservice.txt");
    const std::string key = "TrackingCameraInit: index: ", found_key = "Found camera '";
    std::map<int, std::pair<int, std::string>> init;   // index -> (N of /dev/videoN, subdev), latest start
    std::map<std::string, std::string> name_of;        // subdev -> camera name
    std::string line;
    while (std::getline(in, line)) {
        if (line.find("XRService logging to") != std::string::npos) init.clear(), name_of.clear();
        if (const auto at = line.find(found_key); at != std::string::npos) {
            const auto name_end = line.find('\'', at + found_key.size());
            const auto sub = line.find("v4l_subdev=", at);
            if (name_end != std::string::npos && sub != std::string::npos) {
                const auto sub_end = line.find_first_of(" \t\r", sub + 11);
                name_of[line.substr(sub + 11, sub_end == std::string::npos ? std::string::npos : sub_end - sub - 11)] =
                    line.substr(at + found_key.size(), name_end - at - found_key.size());
            }
            continue;
        }
        const auto at = line.find(key);
        int index = -1, node = -1;
        char subdev[64] = "";
        if (at != std::string::npos &&
            std::sscanf(line.c_str() + at + key.size(), "%d. video device: /dev/video%d. v4l subdevice: %63s", &index,
                        &node, subdev) >= 2 &&
            index >= 0 && index < 4)
            init[index] = {node, subdev};
    }
    std::map<int, std::string> out;
    for (auto &[index, ns] : init) {
        const auto it = name_of.find(ns.second);
        const bool known = it != name_of.end() && std::find(std::begin(names), std::end(names), it->second) != std::end(names);
        out[ns.first] = known ? it->second : names[index];
    }
    return out;
}

const char *camera_for_pipe(int node) {
    char path[64], name[64] = "";
    std::snprintf(path, sizeof path, "/sys/class/video4linux/video%d/name", node);
    std::ifstream f(path);
    f.getline(name, sizeof name);
    if (!std::strcmp(name, "msm_vfe3_video0")) return "slam_right";
    if (!std::strcmp(name, "msm_vfe4_video0")) return "slam_left";
    if (!std::strcmp(name, "msm_vfe2_video0")) return "upper_left";
    if (!std::strcmp(name, "msm_vfe2_video1")) return "upper_right";
    return nullptr;
}

// A setting from ~/.config/frametop.conf (docs/config.md), or FT_<key> from the environment; "" if unset.
std::string setting(const std::string &key) { return ft_conf::Setting(key.c_str(), ""); }

// A number setting into v: unset leaves it, and a value that isn't a number (atof's 0 before)
// warns and leaves it too (docs/config.md). True when it was set.
bool setting_number(const std::string &key, double &v) {
    const std::string t = setting(key);
    double x;
    if (t.empty()) return false;
    if (!ft_conf_number(t.c_str(), &x)) {
        std::fprintf(stderr, "frametop.conf: %s=%s isn't a number; using %g\n", key.c_str(), t.c_str(), v);
        return false;
    }
    v = x;
    return true;
}

// Where SIGUSR1 puts recordings: $XDG_DATA_HOME/frametop/hands (~/.local/share/...).
std::string recordings_dir() {
    const char *data = std::getenv("XDG_DATA_HOME"), *home = std::getenv("HOME");
    std::string dir = data && *data ? data : std::string(home ? home : "") + "/.local/share";
    for (const char *part : {"/frametop", "/hands"}) mkdir((dir += part).c_str(), 0700);
    return dir;
}

double cpu_seconds() {
    rusage r;
    getrusage(RUSAGE_SELF, &r);
    return r.ru_utime.tv_sec + r.ru_stime.tv_sec + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e6;
}

enum class Cams { Mono, Color, All };

const char *cams_name(Cams c) { return c == Cams::Mono ? "mono" : c == Cams::Color ? "color" : "all"; }

bool parse_cams(const std::string &s, Cams &out) {
    if (s == "mono") out = Cams::Mono;
    else if (s == "color") out = Cams::Color;
    else if (s == "all") out = Cams::All;
    else return false;
    return true;
}

// How bright it is, for auto (see the top): the colour frames' mean luma, smoothed over about
// a second, with hysteresis and a 2 s hold each way. No colour frames for 3 s (ft-camd paused
// them, or has none) reads as dim.
struct Lighting {
    double on = 40, off = 25;
    double level = -1;
    bool bright = false;
    uint64_t at_ns = 0, since_ns = 0;   // the last frame; since when it's wanted the other way

    void add(double mean, uint64_t t_ns) {
        const double dt = at_ns && t_ns > at_ns ? (t_ns - at_ns) / 1e9 : 1.0;
        level = level < 0 ? mean : level + (mean - level) * std::min(1.0, dt / 1.0);
        at_ns = t_ns;
    }
    // True when it switched.
    bool update(uint64_t now_ns) {
        if (level >= 0 && now_ns - at_ns > 3'000'000'000ull) level = -1;
        const bool want = level >= 0 && (bright ? level > off : level >= on);
        if (want == bright) return since_ns = 0, false;
        if (!since_ns) since_ns = now_ns;
        if (now_ns - since_ns < 2'000'000'000ull) return false;
        bright = want, since_ns = 0;
        return true;
    }
};

// Writes path through a temporary file, so a reader never sees half of it.
bool write_file(const std::string &path, const std::string &text) {
    const std::string tmp = path + ".tmp";
    FILE *f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    const bool ok = std::fputs(text.c_str(), f) >= 0;
    if (std::fclose(f) != 0 || !ok || std::rename(tmp.c_str(), path.c_str()) != 0) return unlink(tmp.c_str()), false;
    return true;
}

std::string json_bool(std::optional<bool> b) { return !b ? "null" : *b ? "true" : "false"; }
std::string json_str(const std::string &s) { return s.empty() ? "null" : "\"" + s + "\""; }

}  // namespace

int main(int argc, char **argv) {
    // Its name, which hands/ft-hands-stop and the Hand Recorder find it by: run again through
    // /proc/self/exe (ft-camd back, at the end of main) it would be "exe".
    prctl(PR_SET_NAME, "ft-hands", 0, 0, 0);
    double seconds = 0, status = 5;
    int threads = 3, niceness = 5;
    bool int8 = false, publish = true, track = true, gestures_on = true;
    // The models: HANDS_MODELS or --models, else the fine-tuned ones hands/models.sh fetched
    // (models/student, chosen below once --int8 is known: they have no 8-bit files), else the stock ones.
    const std::string model_root = std::string(argv[0]).substr(0, std::string(argv[0]).rfind('/') + 1) + "../models/";
    std::string models;
    std::string pidfile;
    std::string record, ring_path = "/run/user/" + std::to_string(getuid()) + "/" FH_RING_NAME;
    // SteamOS starts user processes on CPUs 0-4 and keeps 5-7 (two A720s and the X4) for
    // SteamVR's compositor, whose threads there run at real-time priority, so they always
    // win. XRService pins its head tracking to 2-3. frame-hands' probes/core_ab.py
    // (2026-09-29, headset on, 3 rounds): on 5-7 a step took 8.4 ms against 13.2 on 2-4,
    // latency 9.6 against 14.1 ms, and the compositor's late frames and CPU/GPU time didn't change.
    std::vector<int> cpus = {5, 6, 7};
    if (const auto c = parse_cpus(setting("HANDS_CPUS").c_str()); !c.empty()) cpus = c;
    if (const std::string m = setting("HANDS_MODELS"); !m.empty()) models = m;
    std::string npu_dir = npu_dir_setting(setting("HANDS_NPU"));   // (the NPU unless switched off: the CPU where ft-npud isn't)
    bool npu_det = setting("HANDS_NPU_DET") == "1";
    // Which side camera is which (see the top): auto, 0 or 1, and where that came from
    std::string sides_mode = setting("HANDS_SWAP_SIDES"), sides_from = "config";
    if (sides_mode.empty()) sides_mode = "auto", sides_from = "default";
    // Which cameras (see the top).
    std::string cams_arg = setting("HANDS_CAMERAS"), bright_arg = setting("HANDS_BRIGHT");
    std::string color_left = setting("HANDS_COLOR_LEFT"), color_crop = setting("HANDS_COLOR_CROP");
    if (cams_arg.empty()) cams_arg = "mono";
    if (bright_arg.empty()) bright_arg = "all";
    if (color_left.empty()) color_left = "color_video0";
    if (color_crop.empty()) color_crop = "none";
    Lighting light;
    setting_number("HANDS_BRIGHT_ON", light.on);
    setting_number("HANDS_BRIGHT_OFF", light.off);
    // How crops are equalized. CLAHE helps the palm search find hands (about 10% more in the
    // dim recording), but makes the landmarks jitter, so they get plain crops.
    Contrast palm_contrast, hand_contrast{Contrast::None};
    double keep_presence = 0.5;   // landmark presence a tracked view needs to stay
    bool misread_guard = setting("HANDS_MISREAD_GUARD") == "1";
    double reacquire = 1.5;
    setting_number("HANDS_REACQUIRE", reacquire);
    double upper_slack_ms = 5;   // out-of-step upper frames this near the sides' join a set (track/frameset.h)
    setting_number("HANDS_UPPER_SLACK_MS", upper_slack_ms);
    bool pair_sides = setting("HANDS_PAIR_SIDES") != "0";
    double hold = 0.6;   // s a lost, established hand is kept and retried before it's forgotten
    // the skeleton fit (track/skeleton.h): published as fh_hands version 2, and as version 1's
    // points and capsules; 0 publishes the One Euro filtered landmarks as before, and no skeleton
    bool skeleton = setting("HANDS_SKELETON") != "0";
    // the hand profile (track/profile.h): this wearer's hand size and shape, kept between runs.
    // Off unless HANDS_PROFILE=1 (what it learns for the search and the pinch isn't measured in
    // replays yet); --profile FILE keeps it somewhere else (and on for a test run).
    bool profile_on = setting("HANDS_PROFILE") == "1";
    std::string profile_path;
    // ...and its parts, each with a switch of its own: where the palm search finds the wearer's hands
    bool profile_search = setting("HANDS_PROFILE_SEARCH") != "0";
    // ...and how far apart the wearer's thumb and index read in a pinch, and out of one
    bool profile_pinch = setting("HANDS_PROFILE_PINCH") != "0";
    PinchParams pinch_params;
    pinch_params.dip = setting("HANDS_PINCH_DIP") == "1";
    setting_number("HANDS_PINCH_FIST_CURL", pinch_params.fist_curl);
    // How easily a pinch lets go (user, 2026-10-11, gaze + hands: "taps and pinches release way too easily
    // even when I haven't actually released them": ends came at 4-6 cm, and grips took pinches 130 ms in):
    // HANDS_PINCH_END (m), HANDS_PINCH_DRAG_OPEN (m), HANDS_PINCH_DRAG_OPEN_S, HANDS_GRIP_TAKEOVER_S.
    auto num = [&](const char *key, double &v, double lo, double hi) {
        if (setting_number(key, v)) v = std::clamp(v, lo, hi);
    };
    num("HANDS_PINCH_END", pinch_params.end_m, 0.025, 0.08);
    num("HANDS_PINCH_DRAG_OPEN", pinch_params.drag_open_m, 0.03, 0.12);
    num("HANDS_PINCH_DRAG_OPEN_S", pinch_params.drag_open_s, 0.0, 1.0);
    num("HANDS_GRIP_TAKEOVER_S", pinch_params.grip_takeover_s, 0.0, 1.0);
    num("HANDS_PINCH_EARLY", pinch_params.early.lead_s, 0.0, 0.1);
    // The fastest tracking rate (HANDS_MAX_HZ, --max-hz): 30 unless XRService runs the SLAM
    // cameras at 60 or 120 Hz with no controller frames (captureSessionSettings.trackingCameras).
    double max_hz = 30;
    num("HANDS_MAX_HZ", max_hz, 10, 120);
    // Track every set with a hand in view at that rate, slow hands too (HANDS_FULL_RATE=1, --full-rate 1).
    bool full_rate = setting("HANDS_FULL_RATE") == "1";
    GripParams grip_params;
    bool gesture_log = false;   // what the pinch and grip detectors measure, 10 times a second
    double record_for = 120, record_hz = 0;   // record_hz: at most this many sets a second (0: all)
    // the flag buffer (see the top)
    bool flag_on = setting("HANDS_FLAG_BUFFER") != "0";
    FlagConfig flag_cfg;
    if (setting_number("HANDS_FLAG_SECONDS", flag_cfg.before_s)) flag_cfg.before_s = std::clamp(flag_cfg.before_s, 1.0, 60.0);
    if (double crop = flag_cfg.crop_px; setting_number("HANDS_FLAG_CROP", crop)) flag_cfg.crop_px = int(std::clamp(crop, 64.0, 512.0));
    if (double mb = double(flag_cfg.max_bytes) / 1048576; setting_number("HANDS_FLAG_MB", mb))
        flag_cfg.max_bytes = size_t(std::clamp(mb, 8.0, 1024.0) * 1048576);
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const bool more = i + 1 < argc;
        if (a == "--seconds" && more) seconds = std::atof(argv[++i]);
        else if (a == "--threads" && more) threads = std::max(1, std::atoi(argv[++i]));
        else if (a == "--status" && more) status = std::atof(argv[++i]);
        else if (a == "--models" && more) models = argv[++i];
        else if (a == "--npu" && more) npu_dir = npu_dir_setting(argv[++i]);
        else if (a == "--npu-det") npu_det = true;
        else if (a == "--nice" && more) niceness = std::atoi(argv[++i]);
        else if (a == "--int8") int8 = true;
        else if (a == "--no-publish") publish = false;
        else if (a == "--no-gestures") gestures_on = false;
        else if (a == "--pinch-begin" && more) pinch_params.begin_m = std::atof(argv[++i]);
        else if (a == "--pinch-end" && more) pinch_params.end_m = std::atof(argv[++i]);
        else if (a == "--pinch-triangulated") pinch_params.triangulated = true;
        else if (a == "--pinch-palm-down" && more) pinch_params.palm_down_max = std::atof(argv[++i]);
        else if (a == "--pinch-dip" && more) pinch_params.dip = std::atoi(argv[++i]) != 0;
        else if (a == "--pinch-early" && more) pinch_params.early.lead_s = std::clamp(std::atof(argv[++i]), 0.0, 0.1);
        else if (a == "--pinch-fist-curl" && more) pinch_params.fist_curl = std::atof(argv[++i]);
        else if (a == "--grip-begin" && more) grip_params.begin = std::atof(argv[++i]);
        else if (a == "--grip-end" && more) grip_params.end = std::atof(argv[++i]);
        else if (a == "--gesture-log") gesture_log = true;
        else if (a == "--swap-sides") sides_mode = "1", sides_from = "option";
        else if (a == "--sides" && more) sides_mode = argv[++i], sides_from = "option";
        else if (a == "--record-only") track = publish = false;
        else if (a == "--ring" && more) ring_path = argv[++i];
        else if (a == "--pidfile" && more) pidfile = argv[++i];
        else if (a == "--record" && more) record = argv[++i];
        else if (a == "--record-for" && more) record_for = std::atof(argv[++i]);
        else if (a == "--max-hz" && more) max_hz = std::clamp(std::atof(argv[++i]), 10.0, 120.0);
        else if (a == "--full-rate" && more) full_rate = std::atoi(argv[++i]) != 0;
        else if (a == "--record-hz" && more) record_hz = std::max(0.0, std::atof(argv[++i]));
        else if (a == "--keep-presence" && more) keep_presence = std::atof(argv[++i]);
        else if (a == "--misread-guard" && more) misread_guard = std::string(argv[++i]) == "1";
        else if (a == "--reacquire" && more) reacquire = std::atof(argv[++i]);
        else if (a == "--upper-slack" && more) upper_slack_ms = std::atof(argv[++i]);
        else if (a == "--pair-sides" && more) pair_sides = std::string(argv[++i]) == "1";
        else if (a == "--hold" && more) hold = std::atof(argv[++i]);
        else if (a == "--skeleton" && more) skeleton = std::string(argv[++i]) != "0";
        else if (a == "--profile" && more) {
            profile_path = argv[++i];
            profile_on = profile_path != "0";
            if (!profile_on) profile_path.clear();
        }
        else if (a == "--flag-buffer" && more) flag_on = std::string(argv[++i]) != "0";
        else if (a == "--cams" && more) cams_arg = argv[++i];
        else if (a == "--bright" && more) bright_arg = argv[++i];
        else if (a == "--bright-on" && more) light.on = std::atof(argv[++i]);
        else if (a == "--bright-off" && more) light.off = std::atof(argv[++i]);
        else if (a == "--color-left" && more) color_left = argv[++i];
        else if (a == "--color-crop" && more) color_crop = argv[++i];
        else if (a == "--contrast" && more) {
            if (!Contrast::parse_pair(argv[++i], palm_contrast, hand_contrast))
                return std::fprintf(stderr, "--contrast MODE or PALM/HAND, each clahe[:CLIP]|none|stretch\n"), 1;
        } else if (a == "--cpus" && more) {
            cpus = parse_cpus(argv[++i]);
            if (cpus.empty()) cpus = {5, 6, 7};
        }
        else {
            std::printf("usage: %s [--seconds N] [--threads N] [--int8] [--status S] [--models DIR] [--nice N] [--no-publish]\n"
                        "          [--no-gestures] (hands for the cutouts only: no pinches or grips)\n"
                        "          [--npu DIR] (landmarks from the NPU student through ft-npud in DIR, an absolute path; /run/ft-npud\n"
                        "                       unless HANDS_NPU names another; 0 or any other word: the CPU models only)\n"
                        "          [--npu-det] (with --npu: the side cameras' palm search on the NPU detector too)\n"
                        "          [--record DIR] [--record-for S] [--record-hz N] [--record-only] [--cpus 5,6,7]\n"
                        "          [--sides auto|0|1] (auto: tell from the hands which side camera is which; 1: exchange them,\n"
                        "          as --swap-sides; 0: as ft-camd names them)\n"
                        "          [--keep-presence P] (0.5) [--ring PATH] (ft-camd's, or ft-ringplay's)\n"
                        "          [--pidfile PATH] (its pid, for hands/ft-hands-stop: see track/pidfile.h)\n"
                        "          [--misread-guard 0|1] (0; 1 for fine-tuned landmark models: see Tracker::set_misread_guard)\n"
                        "          [--reacquire S] (1.5; 0: off: see Tracker::set_reacquire) [--pair-sides 0|1] (1) [--hold S] (0.6)\n"
                        "          [--upper-slack MS] (5; 0: out-of-step upper cameras are dropped: see track/frameset.h)\n"
                        "          [--max-hz N] (30: fast hands; half that slow, 5 idle; HANDS_MAX_HZ)\n"
                        "          [--full-rate 0|1] (0; 1: slow hands get --max-hz too; HANDS_FULL_RATE)\n"
                        "          [--skeleton 0|1] (1: fit a skeleton with the user's bone lengths and publish it; HANDS_SKELETON)\n"
                        "          [--profile FILE|0] (the wearer's hand size and shape, kept between runs: track/profile.h;\n"
                        "          0: none, the default; HANDS_PROFILE=1 keeps it in ~/.local/state/frametop/hands/profile)\n"
                        "          [--flag-buffer 0|1] (1: keep the last seconds for `ft-handsctl flag`; HANDS_FLAG_BUFFER)\n"
                        "          [--cams mono|auto|color|all] (mono) [--bright all|color] (all) [--bright-on L] (40) [--bright-off L] (25)\n"
                        "          [--color-left color_video0|color_video3] [--color-crop none|subtract] (none)\n"
                        "          [--pinch-begin M] (0.020) [--pinch-end M] (0.045) [--pinch-triangulated] [--pinch-palm-down MAX] (1: off)\n"
                        "          [--pinch-dip 0|1] (0; 1: also on a sharp dip, see PinchParams::dip; HANDS_PINCH_DIP)\n"
                        "          [--pinch-early S] (0: off; a pinch begins S seconds before closing fingers meet, see\n"
                        "          PinchParams::early; HANDS_PINCH_EARLY)\n"
                        "          [--pinch-fist-curl R] (1.2; 0: off: no pinch begins on a fist, see PinchParams::fist_curl;\n"
                        "          HANDS_PINCH_FIST_CURL)\n"
                        "          [--grip-begin R] (1.2) [--grip-end R] (1.45) [--gesture-log]\n"
                        "          [--contrast MODE|PALM/HAND] (clahe[:CLIP], none, stretch; default clahe:2/none)\n"
                        "Recording saves every frame set (at most N a second with --record-hz) for S seconds (120) to DIR/sets.bin,\n"
                        "for ft-handreplay; SIGUSR1\n"
                        "starts one in ~/.local/share/frametop/hands/rec-<time>. --record-only records without tracking, so it\n"
                        "can run beside a tracking ft-hands. With ft-camd --with-dark, recordings also get each\n"
                        "camera's newest dark frame, as <name>_dk; with --with-color, the color cameras' as color_video<N>.\n"
                        "auto picks the cameras by the light (see the top of track/main.cpp).\n"
                        "Settings in ~/.config/frametop.conf: HANDS_SWAP_SIDES=auto|0|1, HANDS_CPUS=5,6,7, HANDS_CAMERAS, HANDS_BRIGHT,\n"
                        "HANDS_BRIGHT_ON, HANDS_BRIGHT_OFF, HANDS_COLOR_LEFT, HANDS_COLOR_CROP, HANDS_MISREAD_GUARD=0|1, HANDS_MODELS=DIR,\n"
                        "HANDS_PINCH_DIP=0|1, HANDS_PINCH_FIST_CURL, HANDS_FLAG_BUFFER=0|1, HANDS_FLAG_SECONDS, HANDS_FLAG_CROP, HANDS_FLAG_MB,\n"
                        "HANDS_PROFILE=0|1, HANDS_PROFILE_SEARCH=0|1, HANDS_PROFILE_PINCH=0|1\n"
                        "(FT_<name> overrides).\n",
                        argv[0]);
            return a == "--help" ? 0 : 1;
        }
    }
    const bool automatic = cams_arg == "auto";
    Cams fixed = Cams::Mono, bright_cams = Cams::All;
    if ((!automatic && !parse_cams(cams_arg, fixed)) || !parse_cams(bright_arg, bright_cams) || bright_cams == Cams::Mono)
        return std::fprintf(stderr, "--cams auto|mono|color|all, --bright all|color\n"), 1;
    if (color_crop != "subtract" && color_crop != "none") return std::fprintf(stderr, "--color-crop subtract|none\n"), 1;
    if (sides_mode != "auto" && sides_mode != "0" && sides_mode != "1")
        return std::fprintf(stderr, "--sides (HANDS_SWAP_SIDES) auto, 0 or 1, not %s\n", sides_mode.c_str()), 1;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);   // whole lines to the journal as they come
    if (nice(niceness) < 0) std::perror("nice");   // the VR stack wins contested CPUs
    std::signal(SIGINT, [](int) { g_stop = 1; });
    std::signal(SIGTERM, [](int) { g_stop = 1; });
    std::signal(SIGUSR1, [](int) { g_record = 1; });
    struct PidfileGuard {
        std::string path;
        ~PidfileGuard() { if (!path.empty()) pidfile_remove(path); }
    } pid_guard;
    if (!pidfile.empty()) {
        if (pidfile_write(pidfile)) pid_guard.path = pidfile;
        else std::fprintf(stderr, "--pidfile %s: can't write it\n", pidfile.c_str());
    }

    std::string err;
    std::map<std::string, Camera> calib;
    Ring ring;
    Nets nets;
    Publisher pub;
    GesturePublisher gestures;
    // The middle pinch (thumb to middle fingertip, fh_gestures v3): the same thresholds, and the two
    // exclude each other: each begins only with the thumb nearer its own fingertip (the middle one
    // by 1 cm), and not while the other is down on that hand. A middle pinch also wants the index
    // extended and the hand tracked 5 frames (see PinchParams).
    PinchParams middle_params = pinch_params;
    middle_params.finger = 12, middle_params.other_finger = 8, middle_params.other_margin = 0.01;
    middle_params.extended_finger = 8, middle_params.min_frames = 5;
    middle_params.dip = false;   // the dip rule and the early press are tuned on the index pinch only
    middle_params.early.lead_s = 0;
    pinch_params.other_finger = 12;
    Pinch pinch(pinch_params);
    Pinch middle(middle_params);
    Grip grip(grip_params);
    std::unique_ptr<Recorder> rec;
    uint64_t rec_start = 0, rec_next_ns = 0;   // rec_next_ns: --record-hz's next set, capture clock
    // The side cameras (see the top). names_swapped: slam_left's and slam_right's ring cameras
    // are exchanged from ft-camd's naming. truth: whether ft-camd's naming is backwards, once known.
    bool names_swapped = sides_mode == "1";
    std::optional<bool> truth;
    std::string decided_by, sides_state = "deciding", decision_evidence;
    double decided_after_s = -1;
    if (sides_mode != "auto") truth = names_swapped, decided_by = sides_from, sides_state = "forced";
    std::string rec_dir;
    std::string cams_json;   // which device each calibrated camera is (set below), for the sides files
    std::vector<std::pair<size_t, bool>> rec_names;   // from which recorded set on, names_swapped was what
    // DIR/sides.json beside a recording's sets.bin: how its side cameras are named. A set's
    // names are right when its names_swapped equals swapped (null: not known when recorded).
    auto write_rec_sides = [&] {
        if (!rec) return;
        std::string runs;
        for (auto &[from, sw] : rec_names) runs += (runs.empty() ? "" : ", ") + ("[" + std::to_string(from) + ", " + json_bool(sw) + "]");
        write_file(rec_dir + "/sides.json",
                   "{\"swapped\": " + json_bool(truth) + ", \"decided_by\": " + json_str(truth ? decided_by : "") +
                       ", \"names_swapped\": [" + runs + "]" +
                       (decision_evidence.empty() ? "" : ", \"evidence\": " + decision_evidence) +
                       (cams_json.empty() ? "" : ", \"cameras\": " + cams_json) + "}\n");
    };
    auto start_recording = [&](const std::string &dir, std::string &e) {
        rec = std::make_unique<Recorder>();
        if (!rec->open(dir, e)) return rec.reset(), false;
        rec_dir = dir, rec_names = {{0, names_swapped}};
        write_rec_sides();
        rec_start = mono_ns();
        std::printf("recording to %s for %.0f s\n", dir.c_str(), record_for);
        std::fflush(stdout);
        return true;
    };
    // HANDS_MODEL (Input Settings' Hands page, models/catalog.py): latest (models/student, which
    // hands/models.sh keeps current), stock (models/ncnn), or a downloaded version (models/versions/NAME).
    // None of the fine-tuned ones has 8-bit files, so --int8 always takes the stock ones.
    auto has_models = [](const std::string &dir) {
        return access((dir + "/hand.ncnn.param").c_str(), R_OK) == 0 && access((dir + "/palm.ncnn.param").c_str(), R_OK) == 0;
    };
    if (models.empty()) {
        const std::string pick = setting("HANDS_MODEL");
        const bool name_ok = !pick.empty() && pick.size() <= 64 && std::isalnum((unsigned char)pick[0]) &&
                             pick.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") ==
                                 std::string::npos;
        if (pick == "stock" || pick == "off" || pick == "none") {
            models = model_root + "ncnn";
        } else if (name_ok && pick != "latest") {
            if (!int8 && has_models(model_root + "versions/" + pick)) models = model_root + "versions/" + pick;
            else if (!int8)
                std::fprintf(stderr, "HANDS_MODEL=%s isn't downloaded (Frametop Settings > Hands, or "
                             "models/ft-models fetch hands %s): using the latest\n", pick.c_str(), pick.c_str());
        } else if (!pick.empty() && pick != "latest") {
            std::fprintf(stderr, "HANDS_MODEL=%s isn't a model name: using the latest\n", pick.c_str());
        }
        if (models.empty()) models = model_root + (!int8 && has_models(model_root + "student") ? "student" : "ncnn");
    }
    if (!load_calibration(calib, err) || !ring.open(ring_path.c_str(), err) || !nets.load(models, int8, err) ||
        (publish && (!pub.open(err) || (gestures_on && !gestures.open(pinch, grip, err)))) ||
        (!record.empty() && !start_recording(record, err))) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    if (!ring.alive()) return std::fprintf(stderr, "ft-camd isn't running (no heartbeat)\n"), 1;
    // so a reader can't take an earlier run's file for this one's
    if (publish && !gestures_on) unlink((run_dir() + "/gestures").c_str());

    std::map<std::string, int> index;   // mono calibration name -> ring camera
    std::map<std::string, int> color;   // colour calibration name (color_video<N>) -> ring camera
    // Recorded as they are with each set: "<name>_dk" (ft-camd --with-dark) and "color_video<N>"
    // (--with-color). Recorded names hold 15 characters, so "upper_right_dark" wouldn't fit.
    std::map<std::string, int> dark;
    std::map<std::string, Camera> used;
    // ft-camd's cameras by XRService's numbering, else by capture pipe (see camera_for_pipe);
    // ft-ringplay's (no device) by the name it gives
    const std::map<int, std::string> by_log = cameras_from_xrservice_log();
    const char *named_by = by_log.empty() ? "capture pipe" : "XRService's log";
    for (int i = 0; i < ring.cameras(); ++i) {
        const fh_ring_cam_t &rc = ring.camera(i);
        if (rc.flags & FH_CAM_COLOR) {
            const std::string name = "color_video" + std::to_string(rc.node);
            dark[name] = i, color[name] = i;
            continue;
        }
        const auto it = by_log.find(rc.node);
        const char *name = rc.node < 0                ? rc.name
                           : !by_log.empty()          ? (it == by_log.end() ? nullptr : it->second.c_str())
                                                      : camera_for_pipe(rc.node);
        if (!name || !calib.count(name)) {
            if (!(rc.flags & FH_CAM_DARK)) std::fprintf(stderr, "video%d (%s): not one of the calibrated cameras, left out\n", rc.node, rc.name);
            continue;
        }
        if (int(rc.width) != calib[name].width || int(rc.height) != calib[name].height) {
            std::fprintf(stderr, "video%d (%s) is %ux%u, but %s is calibrated at %dx%d: left out\n", rc.node, rc.name,
                         rc.width, rc.height, name, calib[name].width, calib[name].height);
            continue;
        }
        if (rc.flags & FH_CAM_DARK) {
            dark[std::string(name) + "_dk"] = i;
        } else if (index.count(name)) {
            std::fprintf(stderr, "video%d (%s) would be %s too (video%d is): left out\n", rc.node, rc.name, name,
                         ring.camera(index[name]).node);
        } else {
            index[name] = i, used[name] = calib[name];
            cams_json += std::string(cams_json.empty() ? "" : ", ") + json_str(name) + ": {\"node\": " +
                         std::to_string(rc.node) + ", \"ring\": " + json_str(rc.name) + "}";
        }
    }
    cams_json = "{\"named_by\": " + json_str(named_by) + ", \"cameras\": {" + cams_json + "}}";
    // ft-camd tells the side cameras' buffers apart by XRService's allocation order, which
    // some XRService restarts reverse (see the top).
    const bool have_sides = index.count("slam_left") && index.count("slam_right");
    std::map<std::string, uint64_t> last;       // per camera: the frame last used
    auto exchange_sides = [&] {
        std::swap(index["slam_left"], index["slam_right"]);
        std::swap(last["slam_left"], last["slam_right"]);
        if (dark.count("slam_left_dk") && dark.count("slam_right_dk")) std::swap(dark["slam_left_dk"], dark["slam_right_dk"]);
    };
    if (names_swapped && have_sides) {
        exchange_sides();
        std::printf("side cameras exchanged (%s)\n", sides_from == "option" ? "--sides 1" : "HANDS_SWAP_SIDES=1");
    }
    // the mono cameras the side check may pair (not the colour ones)
    std::map<std::string, Camera> side_cams;
    for (auto &[name, i] : index) side_cams[name] = calib[name];
    SideCheck side_check(side_cams);
    bool checking = track && have_sides && side_check.usable();
    int side_round = 0;   // auto: 0 deciding, then each check after a decision
    if (!track && sides_mode == "auto" && have_sides)
        std::printf("side cameras: as ft-camd names them (--record-only can't tell; the recording's sides.json says so)\n");
    // The colour pair, calibrated (see the top), unless only the mono cameras are wanted.
    if (color.size() == 2 && (automatic || fixed != Cams::Mono)) {
        const std::string left = color.count(color_left) ? color_left : color.begin()->first;
        const std::string right = color.begin()->first == left ? std::next(color.begin())->first : color.begin()->first;
        const fh_ring_cam_t &lc = ring.camera(color[left]);
        std::map<std::string, Camera> cc;
        std::string e, how;
        if (load_color_calibration(cc, left, right, color_crop == "subtract", int(lc.width), int(lc.height), e, &how)) {
            for (auto &[name, cam] : cc) used[name] = cam;
            std::printf("colour cameras: %s is passthrough_left, crop %s, %u x %u, placed by %s\n", left.c_str(), color_crop.c_str(), lc.width,
                        lc.height, how.c_str());
        } else {
            std::fprintf(stderr, "colour cameras left out: %s\n", e.c_str());
            color.clear();
        }
    } else {
        color.clear();
    }
    if (color.empty() && (automatic || fixed != Cams::Mono)) {
        if (!automatic) std::printf("no colour cameras (ft-camd --with-color): tracking with the mono ones\n");
        fixed = Cams::Mono;
    }
    const bool switching = automatic && !color.empty();
    CalibPublisher calib_pub;
    bool calib_on = false;
    if (publish) {
        std::string e;
        calib_on = calib_pub.open(run_dir(), e);
        if (!calib_on) std::fprintf(stderr, "calibration file not written: %s\n", e.c_str());
    }
    auto write_calib = [&] {
        if (!calib_on) return;
        std::vector<CalibCam> cc;
        for (const auto *m : {&index, &color})
            for (const auto &[name, i] : *m)
                if (const auto it = used.find(name); it != used.end()) cc.push_back({name, i, ring.camera(i).node, it->second});
        calib_pub.write(cc, ring.writer_pid(), mono_ns());
    };
    write_calib();
    Cams mode = switching || color.empty() ? Cams::Mono : fixed;
    std::printf("cameras (by %s):", named_by);
    for (auto &[name, i] : index) std::printf(" %s=video%d", name.c_str(), ring.camera(i).node);
    for (auto &[name, i] : color) std::printf(" %s", name.c_str());
    std::printf("  tracking with %s%s  models: %s%s, %d threads on CPUs", cams_name(mode),
                switching ? " (auto: by the light)" : "", models.c_str(), int8 ? " (int8)" : "", threads);
    for (int c : cpus) std::printf(" %d", c);
    std::printf("\n");

    cpu_set_t set;   // the main loop too
    CPU_ZERO(&set);
    for (int c : cpus) CPU_SET(c, &set);
    if (sched_setaffinity(0, sizeof set, &set) < 0) std::perror("sched_setaffinity");
    nets.set_contrast(palm_contrast, hand_contrast);
    Pool pool(threads, cpus);
    std::unique_ptr<NpuSession> npu_session;
    std::unique_ptr<NpuLandmarks> npu;
    std::unique_ptr<NpuDetector> npu_detector;
    std::unique_ptr<QuestFeatures> quest_features;
    std::unique_ptr<QuestHands> quest;
    const std::string engine = setting("HANDS_ENGINE");
    const bool quest_engine = engine == "quest";
    if (!engine.empty() && !quest_engine && engine != "frametop")
        std::fprintf(stderr, "ft-hands: HANDS_ENGINE=%s: not quest or frametop, so frametop\n", engine.c_str());
    std::string quest_dir = setting("HANDS_QUEST");
    if (quest_dir.empty() && quest_engine) quest_dir = "~/.local/share/frametop-research/quest3";
    // ~/ is your home, as Frametop Settings (input-settings/quest_engine.py) and npu/install.sh read it
    if (quest_dir.rfind("~/", 0) == 0 && std::getenv("HOME")) quest_dir = std::getenv("HOME") + quest_dir.substr(1);
    if (!quest_dir.empty()) {
        const std::string th = setting("HANDS_QUEST_THREADS");
        quest = make_quest_hands(quest_dir, setting("HANDS_QUEST_ORT"), setting("HANDS_QUEST_INT8") != "0",
                                 th.empty() ? 2 : std::atoi(th.c_str()));
        if (quest) quest->set_filter(setting("HANDS_QUEST_FILTER") != "0"), quest->set_one_view(setting("HANDS_QUEST_ONE_VIEW") == "1");
    }
    // after the NPU backends and the Quest model it points at, so it goes first on the way out
    Tracker tracker(used, nets, pool);
    PubGate gate;   // hands it can't place with confidence go no further (track/pubgate.h)
    tracker.set_quest(quest.get(), quest_engine);
    const bool quest_fallback = setting("HANDS_QUEST_FALLBACK") == "1";
    tracker.set_quest_fallback(quest_fallback);
    if (quest_engine)
        std::printf("engine: quest%s\n", !quest           ? " (no model: frametop's)"
                                         : quest_fallback ? " (Meta's model leads the hands it holds, frametop's the rest)"
                                                          : " (Meta's model leads the hands it holds, and only those are published)");
    if (!npu_dir.empty()) {
        npu_session = std::make_unique<NpuSession>(npu_dir);
        if (quest && quest->has_heads())
            quest->set_features((quest_features = std::make_unique<QuestFeatures>(*npu_session, quest->backbone_id())).get());
        tracker.set_landmark_batch((npu = std::make_unique<NpuLandmarks>(nets, *npu_session)).get());
        if (npu_det) tracker.set_palm_detector((npu_detector = std::make_unique<NpuDetector>(nets, *npu_session)).get());
    }
    tracker.set_keep_presence(keep_presence);
    tracker.set_max_hz(max_hz);
    tracker.set_full_rate(full_rate);
    tracker.set_misread_guard(misread_guard);
    tracker.set_reacquire(reacquire, 2, true);
    tracker.set_pair_sides(pair_sides);
    tracker.set_hold(reacquire > 0 ? hold : 0.3);
    tracker.set_skeleton(skeleton);
    // The hand profile: the live tracker's (one that publishes), or the file a test run names. A
    // run on a replayed ring without --profile neither reads the wearer's nor writes over it.
    const bool profiling = track && profile_on && (publish || !profile_path.empty());
    profile_pinch = profile_pinch && profiling && gestures_on;
    profile::PinchObserver pinch_seen;   // the wearer's pinches, for the profile
    // ...only the ones the pointer helper turned into a click, a press, a drag or a scroll
    // (hands/include/fh_verdicts.h). With no helper writing verdicts, no pinch counts.
    pinch_seen.confirm = true;
    fh::ShmFile verdicts_file(FH_VERDICTS_FILE, FH_VERDICTS_MAGIC, offsetof(fh_verdicts_t, ring));
    uint64_t verdicts_seen = 0;
    int verdicts_opens = 0;
    auto read_verdicts = [&](int64_t now_ns) {
        fh_verdicts_t v;
        if (!verdicts_file.Read(&v, sizeof v, offsetof(fh_verdicts_t, seq))) return;
        if (verdicts_file.opens != verdicts_opens || v.count < verdicts_seen) verdicts_seen = 0, verdicts_opens = verdicts_file.opens;
        const uint64_t from = std::max(verdicts_seen, v.count > FH_VERDICTS_RING ? v.count - FH_VERDICTS_RING : uint64_t(0));
        for (uint64_t i = from; i < v.count; ++i) {
            const fh_verdict_t &r = v.ring[i % FH_VERDICTS_RING];
            if (r.kind == 0) pinch_seen.verdict(r.side, int64_t(r.begin_ns), r.outcome == FH_VERDICT_DONE, now_ns);
        }
        verdicts_seen = v.count;
    };
    // The pinch detector's distances moved to the wearer's pinches (profile::learned_pinch): at the
    // start, and each time the profile is saved. The ones it was started with are where it moves from.
    const double begin0 = pinch_params.begin_m, dip0 = pinch_params.dip_max_m;
    auto learn_pinch = [&] {
        if (!profile_pinch) return;
        profile::PinchStat both = pinch_seen.stat[0];
        both.add(pinch_seen.stat[1]);
        const profile::PinchLearned l = profile::learned_pinch(both, begin0, dip0);
        const PinchParams &now_p = pinch.params();
        if (std::fabs(l.begin_m - now_p.begin_m) < 0.0005 && std::fabs(l.dip_max_m - now_p.dip_max_m) < 0.0005) return;
        std::printf("hand profile: from %.0f of this wearer's pinches that clicked (80%% reach under %.0f mm, 97%% under %.0f mm) and an idle "
                    "hand's distances (1%% under %.0f mm): a pinch begins under %.0f mm (%.0f before), a dip counts under %.0f mm "
                    "(%.0f before)\n",
                    both.tap_n(), 1000 * profile::quantile(both.taps, 0.80), 1000 * profile::quantile(both.taps, 0.97),
                    1000 * profile::quantile(both.idle, 0.01), 1000 * l.begin_m, 1000 * now_p.begin_m, 1000 * l.dip_max_m,
                    1000 * now_p.dip_max_m);
        pinch.set_learned(l.begin_m, l.dip_max_m);
    };
    profile::Profile prof, loaded;   // loaded: as the file was at the start (what a save merges this run into)
    std::string prof_text;   // what the file holds
    int prof_saves = 0;
    bool guest_wearer = false;   // true once this run's hands diverge from the saved profile: stop saving
    if (profiling) {
        if (profile_path.empty()) profile_path = profile::default_path();
        std::string perr;
        if (!profile::load(profile_path, prof, perr)) std::printf("hand profile: %s: learning afresh\n", perr.c_str());
        tracker.set_user_scale(true);
        loaded = prof;
        for (int s = 0; s < 2; ++s) {
            skel::Shape sh;
            if (profile::prior_shape(prof.side[s], sh)) tracker.skeleton().set_prior(s, sh);
            tracker.set_scale_prior(s, prof.side[s].scale);
        }
        if (profile_search) {
            tracker.set_tile_learning(true);
            tracker.seed_tile_stats(prof.tiles);
        }
        if (profile_pinch)
            for (int s = 0; s < 2; ++s) pinch_seen.stat[s] = prof.pinch[s];
        if (prof.empty()) {
            std::printf("hand profile: none yet in %s: learning this wearer's hands\n", profile_path.c_str());
        } else {
            prof_text = profile::text(prof);
            std::printf("hand profile: %s:", profile_path.c_str());
            for (int s = 0; s < 2; ++s)
                std::printf(" %s size %.2f (%ld frames), shape %d/%d settled;", s ? "right" : "left", prof.side[s].scale.value,
                            prof.side[s].scale.n, prof.side[s].settled(), skel::kQuantities);
            double tries = 0, finds = 0;
            for (const auto &[cam, stats] : prof.tiles)
                for (const profile::TileStat &t : stats) tries += t.tries, finds += t.finds;
            std::printf(" the search has %.0f finds in %.0f tries%s; %.0f pinches%s\n", finds, tries,
                        profile_search ? "" : " (not used: HANDS_PROFILE_SEARCH=0)", prof.pinch[0].tap_n() + prof.pinch[1].tap_n(),
                        profile_pinch ? "" : " (not used)");
        }
        learn_pinch();
    }
    // Second-wearer check: if this run's settled hand shape or size diverges from the loaded profile,
    // revert to this session's own measurements and leave the saved file untouched.
    auto check_wearer = [&] {
        if (!profiling || guest_wearer || loaded.empty()) return;
        profile::Side run[2];
        for (int s = 0; s < 2; ++s) {
            tracker.skeleton().calibration(s).quantities(run[s].q, run[s].n);
            run[s].scale = tracker.user_scale(s);
        }
        double ratio = 1.0;
        if (!profile::wearer_mismatch(loaded, run, &ratio)) return;
        guest_wearer = true;
        tracker.clear_scale_prior();
        tracker.skeleton().clear_prior();
        tracker.set_tile_learning(false);
        if (profile_pinch) pinch.set_learned(begin0, dip0);
        std::printf("hand profile: these hands differ from the saved profile (ratio %.2f): using this session's measurements only and leaving %s untouched\n",
                    ratio, profile_path.c_str());
        std::fflush(stdout);
    };
    // Writes the profile when what the tracker knows has changed: every few minutes, and as it stops
    // (last). The file is written on a thread of its own (profile::Saver: the disk can make it
    // wait, and this is the tracking loop), but for the last one, which is waited for.
    profile::Saver saver;
    std::string writing_text;   // what the write under way holds
    auto save_profile = [&](bool last) {
        if (!profiling) return;
        if (last) saver.wait();
        bool wrote = false;
        std::string werr;
        if (saver.finished(wrote, werr)) {
            if (wrote) prof_text = writing_text, ++prof_saves;
            else std::printf("hand profile: not saved: %s\n", werr.c_str());
        }
        check_wearer();
        if (guest_wearer) return;
        for (int s = 0; s < 2; ++s) {
            profile::Side run;
            tracker.skeleton().calibration(s).quantities(run.q, run.n);
            run.scale = tracker.user_scale(s);
            profile::merge(loaded.side[s], run, prof.side[s]);
        }
        if (profile_search) {
            prof.tiles = tracker.tile_stats();
            profile::forget_old(prof.tiles);
            tracker.seed_tile_stats(prof.tiles);   // the tracker's counts are halved with the file's
        }
        if (profile_pinch) {
            for (int s = 0; s < 2; ++s) prof.pinch[s] = pinch_seen.stat[s];
            learn_pinch();
        }
        if (prof.empty()) return;
        const std::string now_text = profile::text(prof);
        if (now_text == prof_text) return;
        if (!last) {
            if (saver.start(profile_path, prof)) writing_text = now_text;   // else: with the next one
            return;
        }
        std::string perr;
        if (profile::save(profile_path, prof, perr)) prof_text = now_text, ++prof_saves;
        else std::printf("hand profile: not saved: %s\n", perr.c_str());
    };
    uint64_t t_profile = mono_ns(), t_guest = t_profile;
    std::map<std::string, std::vector<uint8_t>> pixels;
    // A mono set is the side pair's newer frames (all the mono cameras' without both sides) with
    // the upper pair's from the same moment. XRService keeps the uppers in step with the sides,
    // but when it restarts its cameras (the colour cameras changing hands, or the module plugged
    // in or out) they may stay out of step ("Set upper camera driver not in-sync", 2026-10-17:
    // 40 fps against the sides' 30, no dark frames, for good; hands/camsync.py). Waiting for
    // all four to meet then left 6-7 sets a second. Out of step, a set takes an upper frame
    // captured within --upper-slack of the side pair's, and goes without one otherwise
    // (track/frameset.h); with --upper-slack 0, sets hold the side pair alone (until the uppers
    // keep meeting them again).
    std::vector<std::string> lead, follow;
    for (auto &[name, i] : index)
        (!have_sides || name == "slam_left" || name == "slam_right" ? lead : follow).push_back(name);
    bool follow_in_step = true;
    double follow_rate = 1;      // how often the uppers met a set lately (a moving average)
    const uint64_t upper_slack = uint64_t(std::max(0.0, upper_slack_ms) * 1e6);
    int loose_sets = 0, loose_joined = 0;   // out of step: sets made, and sets an upper frame joined
    uint64_t prev_t0 = 0, prev_t1 = 0;
    // a camera's frame from within 3 ms of the set's frames (taken t0 to t1), newer than after, or 0
    auto follow_frame = [&](int i, uint64_t t0, uint64_t t1, uint64_t after) -> uint64_t {
        uint64_t n = ring.latest(i);
        for (int k = 0; k < 4 && n > after; ++k, --n) {
            fh_ring_slot_t m;
            if (!ring.meta(i, n, &m)) continue;
            if (m.capture_ns + 3'000'000 < t1) break;   // older than the set: earlier ones are too
            if (m.capture_ns <= t0 + 3'000'000) return n;
        }
        return 0;
    };
    // Did camera i take a frame within 3 ms of t0 to t1? 1 yes, 0 no, -1 can't tell: the ring
    // (4 frames) no longer reaches back that far, as when a step took long.
    auto met_set = [&](int i, uint64_t t0, uint64_t t1) -> int {
        const uint64_t latest = ring.latest(i);
        for (uint64_t n = latest; n > 0 && latest - n < 4; --n) {
            fh_ring_slot_t m;
            if (!ring.meta(i, n, &m)) return -1;
            if (m.capture_ns + 3'000'000 < t1) return 0;
            if (m.capture_ns <= t0 + 3'000'000) return 1;
        }
        return -1;
    };
    // Camera i's newest frames (up to the ring's 4) after frame AFTER, for frameset::nearest.
    auto recent_shots = [&](int i, uint64_t after) {
        std::vector<frameset::Shot> shots;
        const uint64_t latest = ring.latest(i);
        for (uint64_t n = latest; n > after && n > 0 && latest - n < 4; --n) {
            fh_ring_slot_t m;
            if (ring.meta(i, n, &m)) shots.push_back({n, m.capture_ns});
        }
        return shots;
    };
    // Can camera i still deliver a frame within --upper-slack after t1? (its period from its last two)
    auto may_follow = [&](int i, uint64_t t1) {
        const uint64_t latest = ring.latest(i);
        fh_ring_slot_t a, b;
        return latest > 1 && ring.meta(i, latest - 1, &a) && ring.meta(i, latest, &b) &&
               frameset::may_come(a.capture_ns, b.capture_ns, t1, upper_slack);
    };
    // A set used or passed by: did the uppers meet the one before it? (theirs have come by now)
    auto note_step = [&](uint64_t t0, uint64_t t1) {
        int met = 1;
        if (!follow.empty() && prev_t1)
            for (const std::string &name : follow) met = std::min(met, met_set(index[name], prev_t0, prev_t1));
        if (!follow.empty() && prev_t1 && met >= 0) {
            follow_rate += 0.1 * (met - follow_rate);
            if (follow_in_step && follow_rate < 0.5) {
                follow_in_step = false;
                if (!upper_slack)
                    for (const std::string &name : follow) tracker.drop_camera(name);
                std::printf("upper cameras out of step with the side ones (XRService's \"upper camera driver not in-sync\", "
                            "after it restarted its cameras): %s. hands/camsync.py says what restarted them, and "
                            "hands/ft-camwatch --resync brings them back.\n",
                            upper_slack ? "their frames join a set when taken near the side pair's" : "tracking with the side pair alone");
                std::fflush(stdout);
            } else if (!follow_in_step && follow_rate > 0.95) {
                follow_in_step = true;
                std::printf("upper cameras in step with the side ones again: tracking with all four\n");
                std::fflush(stdout);
            }
        }
        prev_t0 = t0, prev_t1 = t1;
    };
    // The flag buffer (see the top), and its request file.
    std::unique_ptr<FlagBuffer> flags;
    const std::string flag_file = run_dir() + "/flag";
    if (flag_on && track) {
        flags = std::make_unique<FlagBuffer>(flag_cfg);
        char cfg[1024];
        std::string cpu_list;
        for (int c : cpus) cpu_list += (cpu_list.empty() ? "" : ",") + std::to_string(c);
        std::snprintf(cfg, sizeof cfg,
                      "{\"models\": %s, \"int8\": %s, \"threads\": %d, \"cpus\": \"%s\", \"cams\": \"%s\", \"bright\": \"%s\", "
                      "\"keep_presence\": %.2f, \"misread_guard\": %s, \"reacquire\": %.2f, \"pair_sides\": %s, \"hold\": %.2f, "
                      "\"skeleton\": %s, \"gestures\": %s, \"pinch_begin\": %.3f, \"pinch_end\": %.3f, \"pinch_dip\": %s, \"pinch_early\": %.3f, "
                      "\"pinch_fist_curl\": %.2f, \"grip_begin\": %.2f, "
                      "\"grip_end\": %.2f, \"sides\": \"%s\", \"flag_seconds\": %.1f, \"flag_crop\": %d, \"flag_mb\": %.0f}",
                      json_string(models).c_str(), int8 ? "true" : "false", threads, cpu_list.c_str(), cams_arg.c_str(),
                      bright_arg.c_str(), keep_presence, misread_guard ? "true" : "false", reacquire, pair_sides ? "true" : "false",
                      hold, skeleton ? "true" : "false", gestures_on ? "true" : "false", pinch_params.begin_m, pinch_params.end_m,
                      pinch_params.dip ? "true" : "false", pinch_params.early.lead_s, pinch_params.fist_curl, grip_params.begin, grip_params.end,
                      sides_mode.c_str(), flag_cfg.before_s, flag_cfg.crop_px,
                      flag_cfg.max_bytes / 1048576.0);
        flags->set_static(cameras_json(used), cfg);
    }
    struct stat flag_st;   // a request left from before this run is stale
    if (stat(flag_file.c_str(), &flag_st) == 0 && std::time(nullptr) - flag_st.st_mtime > 10) unlink(flag_file.c_str());
    uint64_t t_flag_check = 0;
    int passed_by = 0;   // camera sets skipped at the current rate since the last status line
    size_t flags_told = 0;
    std::string flag_error_told;
    std::map<std::string, uint64_t> lit_seen;   // per colour camera: the frame last counted for the light
    const uint64_t start = mono_ns();
    uint64_t t_status = start, next_ns = 0, t_want = 0, t_glog = 0;
    double cpu0 = cpu_seconds();
    std::vector<double> lat;
    double hands_sum = 0, resid_sum = 0;
    int resid_n = 0, left_sets = 0, right_sets = 0, both_sets = 0, color_steps = 0;
    // The mono cameras' delay from capture to dequeue (their capture clock is CLOCK_MONOTONIC_RAW),
    // to place the colour frames, whose capture clock is their own (see the top).
    double mono_delay_ns = -1;
    const std::string want_file = run_dir() + "/color-fps";
    // A reader that needs the full rate writes it to want-hz and keeps the file fresh: ft-screens,
    // while a hand is near one of its panels (a poke's latency at 15 Hz doubles). Older than 1 s
    // (by its mtime), it lapses. Checked 5 times a second.
    const std::string want_hz_file = run_dir() + "/want-hz";
    double want_hz = 0;
    uint64_t t_want_hz = 0;
    // The side cameras' naming, for the hand recorder and other tools (hands/rec/session.py
    // reads it): written by a tracking, publishing ft-hands at the start, on every change and
    // every 2 s, and removed when it exits. swapped: ft-camd's naming is backwards (null: not
    // known yet); names_swapped: whether this ft-hands exchanged them; ring_ino: the ring file's
    // inode (a new ft-camd makes a new one, and the decision is only good for that run).
    const std::string sides_file = run_dir() + "/sides.json";
    const bool write_sides_file = publish && track;
    struct stat ring_st{};
    stat(ring_path.c_str(), &ring_st);
    uint64_t t_sides = 0;
    auto write_sides = [&] {
        if (!write_sides_file) return;
        t_sides = mono_ns();
        write_file(sides_file,
                   "{\"pid\": " + std::to_string(getpid()) + ", \"ring_ino\": " + std::to_string(ring_st.st_ino) +
                       ", \"mode\": \"" + sides_mode + "\", \"state\": \"" + sides_state + "\", \"swapped\": " +
                       json_bool(truth) + ", \"decided_by\": " + json_str(truth ? decided_by : "") +
                       ", \"names_swapped\": " + json_bool(names_swapped) +
                       ", \"decided_after_s\": " + std::to_string(decided_after_s) +
                       ", \"evidence\": " + (decision_evidence.empty() ? "null" : decision_evidence) +
                       ", \"checking\": " + (checking ? side_check.json() : "null") +
                       ", \"cameras\": " + (cams_json.empty() ? "null" : cams_json) +
                       ", \"updated_ns\": " + std::to_string(mono_ns()) + "}\n");
    };
    write_sides();
    // A verdict from the side check (see the top and track/sides.h).
    auto side_verdict = [&](SideCheck::Verdict v, uint64_t now) {
        const bool backwards = v == SideCheck::Swapped;   // relative to the names as they are now
        const double after = (now - start) / 1e9;
        const std::string ev = side_check.json(), text = side_check.summary();
        if (sides_mode != "auto") {   // forced: the names stay; if the hands disagree, they're the truth
            const std::string what = (sides_from == "option" ? "--sides " : "HANDS_SWAP_SIDES=") + sides_mode;
            if (backwards)
                std::printf("side cameras: %s looks WRONG: the hands say the side cameras are the other way round (%s). "
                            "Tracking keeps the forced names; recordings are labelled by the hands. Use auto.\n",
                            what.c_str(), text.c_str());
            else
                std::printf("side cameras: %s agrees with the hands (%s)\n", what.c_str(), text.c_str());
            sides_state = backwards ? "forced, disagrees" : "forced, agrees";
            if (backwards) truth = !names_swapped, decided_by = "auto", decided_after_s = after;
            decision_evidence = ev;
            checking = false;
        } else if (side_round == 0 || backwards) {
            if (backwards) {
                exchange_sides();
                write_calib();
                names_swapped = !names_swapped;
                tracker.exchange("slam_left", "slam_right");
                if (rec) rec_names.push_back({rec->added(), names_swapped});
            }
            const bool reversed = side_round > 0;
            truth = names_swapped, decided_by = "auto", decided_after_s = after, decision_evidence = ev;
            sides_state = reversed ? "decided, reversed" : "decided";
            std::printf("side cameras: %s after %.1f s (%s)\n",
                        reversed ? "decision REVERSED" : names_swapped ? "SWAPPED, now exchanged" : "as named", after,
                        text.c_str());
            // check once more with the new names, more strictly; at most two changes
            side_check.reset();
            side_check.min_clean = 20, side_check.min_votes = 40;
            checking = ++side_round < 3;
        } else {
            std::printf("side cameras: confirmed after %.1f s (%s)\n", after, text.c_str());
            sides_state = "confirmed";
            checking = false;
        }
        std::fflush(stdout);
        write_rec_sides();
        write_sides();
    };

    // The colour pair's newest frames if both are newer than last used and taken together
    // (their own clock): their time, on the mono cameras' capture clock, else 0.
    auto color_pair = [&](int64_t raw_off, bool copy, std::map<std::string, Image> &images) -> uint64_t {
        fh_ring_slot_t meta[2];
        std::string names[2];
        uint64_t n[2];
        int k = 0;
        for (auto &[name, i] : color) {
            names[k] = name, n[k] = ring.latest(i);
            if (n[k] <= last[name] || !ring.meta(i, n[k], &meta[k])) return 0;
            ++k;
        }
        if (k != 2 || mono_delay_ns < 0) return 0;
        const int64_t apart = int64_t(meta[0].capture_ns) - int64_t(meta[1].capture_ns);
        if (std::llabs(apart) > 3'000'000) return 0;   // one is a frame ahead: wait for the other
        const uint64_t dq = std::min(meta[0].dqbuf_ns, meta[1].dqbuf_ns);
        const uint64_t t = uint64_t(int64_t(dq) - int64_t(mono_delay_ns) + raw_off);
        if (!copy) return t;
        for (int j = 0; j < 2; ++j) {
            const int i = color[names[j]];
            if (!ring.read(i, n[j], pixels[names[j]], &meta[j])) return 0;
            const auto &c = ring.camera(i);
            images[names[j]] = {pixels[names[j]].data(), int(c.width), int(c.height), int(c.width)};
        }
        for (int j = 0; j < 2; ++j) last[names[j]] = n[j];
        return t;
    };
    auto switch_to = [&](Cams to, const char *why) {
        if (to == mode) return;
        for (auto &[name, cam] : used) {
            const bool is_color = color.count(name) > 0;
            const bool keep = to == Cams::All || (to == Cams::Color) == is_color;
            if (!keep) tracker.drop_camera(name);
        }
        std::printf("cameras: %s -> %s (%s)\n", cams_name(mode), cams_name(to), why);
        mode = to;
    };
    auto ambient = [&] {   // the mono cameras' dark frames: the room's IR light
        double sum = 0;
        int n = 0;
        for (auto &[name, i] : index)
            if (ring.camera(i).dark_mean > 0) sum += ring.camera(i).dark_mean, ++n;
        return n ? sum / n : -1;
    };

    // Parking (see "Parked" at the top): run_dir/park says so; ft-camd hears it through hands-want.
    const std::string park_file = run_dir() + "/park", hands_want_file = run_dir() + "/hands-want";
    const char *xdg_run = std::getenv("XDG_RUNTIME_DIR");
    const std::string testbench_file = (xdg_run && *xdg_run ? std::string(xdg_run) : "/run/user/" + std::to_string(getuid())) +
                                       "/frametop-testbench/hands";
    const std::string held_file = run_dir() + "/held";   // another producer's turn (see the top)
    const std::string needed_file = run_dir() + "/needed";   // a reader that needs live hands (see the top)
    const bool can_park = track && publish;
    bool parked = false, lent = false;   // lent: parked for another producer, which reads the ring
    uint64_t t_park = 0, t_hands_want = 0;
    // run_dir/npu: whether the NPU tracks, for the palm menu's warning (screens/vrquick.cpp): with the NPU on
    // (HANDS_NPU), "npu", "parked", or "cpu " and why, rewritten every 2 s (a reader takes one over 10 s old for
    // no tracker); with it off, no file.
    const std::string npu_status_file = run_dir() + "/npu";
    uint64_t t_npu_status = 0;
    if (!npu_session) unlink(npu_status_file.c_str());
    int exit_code = 0;
    // A flag request (see the top): taken, and answered with a folder.
    auto take_flag = [&] {
        std::ifstream f(flag_file);
        if (!f) return;
        std::map<std::string, std::string> kv;
        std::string line;
        while (std::getline(f, line))
            if (const auto eq = line.find('='); eq != std::string::npos) kv[line.substr(0, eq)] = line.substr(eq + 1);
        unlink(flag_file.c_str());
        const std::string dir = kv["dir"];
        if (dir.empty() || dir[0] != '/') return (void)std::printf("flag: no folder in the request\n");
        auto num = [&](const char *k) { return kv[k].empty() ? std::string("null") : std::to_string(std::atof(kv[k].c_str())); };
        char light_json[160];
        std::snprintf(light_json, sizeof light_json, "{\"cams\": \"%s\", \"level\": %.1f, \"ambient_ir\": %.1f}", cams_name(mode),
                      light.level, ambient());
        FlagRequest req;
        req.dir = dir;
        req.fields = "\"source\": \"ft-hands\", \"flag_unix\": " + num("flag_unix") + ", \"note\": " + json_string(kv["note"], true) +
                     ", \"said_unix\": " + num("said_unix") + ", \"models\": " + json_string(models) +
                     ", \"sides\": {\"names_swapped\": " + json_bool(names_swapped) + ", \"swapped\": " + json_bool(truth) +
                     "}, \"light\": " + light_json + ", \"parked\": " + (parked ? "true" : "false");
        if (!flags) {   // no buffer: the folder says why
            mkdir(dir.c_str(), 0700);
            write_file(dir + "/manifest.json", "{\"version\": 1, " + req.fields +
                                                   ", \"error\": \"no flag buffer (HANDS_FLAG_BUFFER=0, or not tracking)\"}\n");
            std::printf("flag: %s (no buffer: HANDS_FLAG_BUFFER=0)\n", dir.c_str());
        } else if (flags->flag(req, int64_t(mono_ns()) + raw_minus_mono_ns(), kv["note"])) {
            std::printf("flag: %s%s%s, written in %.0f s\n", dir.c_str(), kv["note"].empty() ? "" : ": ", kv["note"].c_str(),
                        flags->config().after_s);
        } else {
            std::printf("flag: one is already being taken%s\n", kv["note"].empty() ? "" : " (its note added)");
        }
        std::fflush(stdout);
    };
    while (!g_stop && (seconds <= 0 || (mono_ns() - start) / 1e9 < seconds)) {
        if (mono_ns() - t_flag_check > 250'000'000) {
            t_flag_check = mono_ns();
            if (stat(flag_file.c_str(), &flag_st) == 0 && flag_st.st_uid == getuid()) take_flag();
            if (flags) {
                flags->tick(int64_t(mono_ns()) + raw_minus_mono_ns());
                const FlagBuffer::Stats fs = flags->stats();
                if (fs.flags != flags_told || fs.last_error != flag_error_told) {
                    if (fs.flags != flags_told) std::printf("flag written: %s\n", fs.last_dir.c_str());
                    if (!fs.last_error.empty() && fs.last_error != flag_error_told) std::printf("flag failed: %s\n", fs.last_error.c_str());
                    flags_told = fs.flags, flag_error_told = fs.last_error;
                    std::fflush(stdout);
                }
            }
        }
        if (!ring.alive()) {
            std::fprintf(stderr, "ft-camd stopped\n");
            exit_code = 2;
            break;
        }
        if (npu_session && publish && mono_ns() - t_npu_status > 2'000'000'000ull) {
            t_npu_status = mono_ns();
            // connected to a daemon serving the other engine's model leaves the engine's work on the CPU all the
            // same (Frametop's engine with HANDS_QUEST: its landmark model is what matters)
            const char *refused = !npu_session->connected()            ? nullptr
                                  : quest_engine && quest_features      ? quest_features->refusal()
                                  : npu_session->heads().backbone       ? "serves the Quest model's backbone"
                                                                        : nullptr;
            const std::string line = npu_session->status(parked, refused) + "\n", tmp = npu_status_file + ".new";
            if (std::FILE *f = std::fopen(tmp.c_str(), "w")) {
                const bool ok = std::fputs(line.c_str(), f) >= 0;
                if (std::fclose(f) == 0 && ok) std::rename(tmp.c_str(), npu_status_file.c_str());
            }
        }
        if (can_park && mono_ns() - t_park > 250'000'000) {
            t_park = mono_ns();
            struct stat pst;
            ParkInputs in;
            in.testbench = file_fresh(testbench_file), in.park = stat(park_file.c_str(), &pst) == 0;
            in.held = file_fresh(held_file), in.needed = file_fresh(needed_file), in.recording = rec || g_record;
            const ParkState ps = park_decide(in);
            lent = ps.lent;
            if (ps.parked != parked) {
                parked = ps.parked;
                std::printf("%s\n", !parked                         ? "unparked: tracking again"
                                    : ps.why == ParkWhy::testbench ? "parked: the testbench publishes fake hands (models stay loaded)"
                                    : ps.why == ParkWhy::other     ? "parked: another producer publishes the hands (run_dir/held; models stay loaded)"
                                                                   : "parked: no tracking until run_dir/park goes (models stay loaded)");
                std::fflush(stdout);
                // ft-npud serves one client at a time: a parked tracker lets another one have it
                if (parked && npu_session) npu_session->release();
                if (parked) {
                    // the hands are gone for every reader, and a gesture down ends, as lost
                    pub.write({}, mono_ns());
                    if (gestures_on) {
                        pinch.release(int64_t(mono_ns()));
                        middle.release(int64_t(mono_ns()));
                        grip.release(int64_t(mono_ns()));
                        gestures.write(pinch, grip, mono_ns(), &middle);
                    }
                    t_hands_want = 0;
                } else {
                    unlink(hands_want_file.c_str());
                    next_ns = 0;
                    // a gesture the producer that had the file left down is over (it let go or died)
                    if (gestures_on) gestures.end_left_down();
                }
            }
        }
        if (parked) {
            if (!lent && mono_ns() - t_hands_want > 1'000'000'000ull) {  // fresh, so ft-camd keeps idling
                t_hands_want = mono_ns();
                write_file(hands_want_file, "0\n");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        const uint64_t now0 = mono_ns();
        const int64_t raw_off = raw_minus_mono_ns();

        // The light, from the colour frames' brightness (their slot headers only).
        for (auto &[name, i] : color) {
            fh_ring_slot_t m;
            const uint64_t n = ring.latest(i);
            if (n && n != lit_seen[name] && ring.meta(i, n, &m)) light.add(m.mean, m.dqbuf_ns), lit_seen[name] = n;
        }
        if (switching && light.update(now0)) {
            char why[96];
            std::snprintf(why, sizeof why, "colour frames at %.0f, ambient IR %.1f", light.level, ambient());
            switch_to(light.bright ? bright_cams : Cams::Mono, why);
        }
        // Ask ft-camd for the colour cameras' full rate while tracking or recording with them.
        const bool want_color = !color.empty() && (mode != Cams::Mono || rec || g_record);
        if (!color.empty() && now0 - t_want > 1'000'000'000) {
            t_want = now0;
            // ...and a couple a second for telling the light by them (ft-camd sends none unasked)
            if (want_color || switching) {
                if (FILE *f = std::fopen(want_file.c_str(), "w")) std::fputs(want_color ? "30\n" : "2\n", f), std::fclose(f);
            } else {
                unlink(want_file.c_str());
            }
        }

        if (now0 - t_want_hz > 200'000'000) {
            t_want_hz = now0, want_hz = 0;
            struct stat st;
            timespec rt;
            clock_gettime(CLOCK_REALTIME, &rt);
            if (stat(want_hz_file.c_str(), &st) == 0 && st.st_uid == getuid() &&
                (rt.tv_sec - st.st_mtim.tv_sec) * 1e9 + (rt.tv_nsec - st.st_mtim.tv_nsec) < 1e9)
                if (FILE *f = std::fopen(want_hz_file.c_str(), "r")) {
                    if (std::fscanf(f, "%lf", &want_hz) != 1 || !(want_hz > 0)) want_hz = 0;
                    want_hz = std::min(want_hz, max_hz);
                    std::fclose(f);
                }
        }
        const bool use_mono = mode != Cams::Color, use_color = mode != Cams::Mono;
        const bool mono_driven = use_mono || rec || g_record || !track;
        std::map<std::string, Image> images;
        uint64_t tmin = UINT64_MAX, dq = 0;

        if (mono_driven) {
            // a new frame set: the side pair has newer frames, taken at the same moment (see lead)
            std::map<std::string, uint64_t> latest;
            bool ready = true;
            for (const std::string &name : lead) {
                latest[name] = ring.latest(index[name]);
                ready = ready && latest[name] > last[name];
            }
            if (!ready) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            uint64_t t0 = UINT64_MAX, t1 = 0, lead_dq = 0;
            bool met = true;
            for (const std::string &name : lead) {
                fh_ring_slot_t meta;
                met = met && ring.meta(index[name], latest[name], &meta);
                if (met) t0 = std::min(t0, meta.capture_ns), t1 = std::max(t1, meta.capture_ns), lead_dq = std::max(lead_dq, meta.dqbuf_ns);
            }
            if (!met || t1 - t0 > 3'000'000) {   // one is a frame ahead: wait for the other
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            // the uppers' frames from the same moment: in step, theirs may be a few ms behind
            std::map<std::string, uint64_t> with;
            const bool loose = !follow_in_step && upper_slack;   // out of step: the nearest frame, or none
            if (follow_in_step)
                for (const std::string &name : follow)
                    if (const uint64_t n = follow_frame(index[name], t0, t1, last[name])) with[name] = n;
            if (follow_in_step && with.size() < follow.size() && mono_ns() < lead_dq + 8'000'000) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            if (loose) {
                bool coming = false;   // a frame near enough may still arrive: wait a little for it
                for (const std::string &name : follow) {
                    const std::vector<frameset::Shot> shots = recent_shots(index[name], last[name]);
                    if (const uint64_t n = frameset::nearest(shots, t0, t1, upper_slack)) with[name] = n;
                    else coming = coming || may_follow(index[name], t1);
                }
                if (coming && with.size() < follow.size() && mono_ns() < lead_dq + upper_slack + 2'000'000) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    continue;
                }
            }
            const bool full = follow_in_step && with.size() == follow.size();   // recordings keep only these
            // not needed at the current rate, and not recorded: skip it without copying images
            if (track && !rec && !g_record && t0 < next_ns) {
                ++passed_by;
                note_step(t0, t1);
                for (const std::string &name : lead) last[name] = latest[name];
                for (auto &[name, n] : with) last[name] = n;
                continue;
            }
            for (auto &[name, n] : with) latest[name] = n;
            std::vector<SetFrame> frames;
            uint64_t tmax = 0;
            bool ok = true;
            for (auto &[name, n] : latest) {
                const int i = index[name];
                fh_ring_slot_t meta;
                if (loose && with.count(name)) {   // an out-of-step upper: left out if it was overwritten
                    if (!ring.read(i, n, pixels[name], &meta) || !frameset::nearest({{n, meta.capture_ns}}, t0, t1, upper_slack))
                        continue;
                    const auto &c = ring.camera(i);
                    images[name] = {pixels[name].data(), int(c.width), int(c.height), int(c.width)};
                    continue;
                }
                ok = ok && ring.read(i, n, pixels[name], &meta);
                if (!ok) break;
                const auto &c = ring.camera(i);
                images[name] = {pixels[name].data(), int(c.width), int(c.height), int(c.width)};
                frames.push_back({name, pixels[name].data(), c.width, c.height, meta.capture_ns, meta.dqbuf_ns});
                tmin = std::min(tmin, meta.capture_ns), tmax = std::max(tmax, meta.capture_ns), dq = std::max(dq, meta.dqbuf_ns);
                const double delay = double(int64_t(meta.dqbuf_ns) - (int64_t(meta.capture_ns) - raw_off));
                mono_delay_ns = mono_delay_ns < 0 ? delay : mono_delay_ns + 0.02 * (delay - mono_delay_ns);
            }
            if (!ok || tmax - tmin > 3'000'000) {   // torn, or a camera is a frame behind
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            note_step(t0, t1);
            for (auto &[name, n] : latest) last[name] = n;
            if (loose) {
                ++loose_sets;
                for (const std::string &name : follow)
                    if (images.count(name)) {
                        ++loose_joined;
                        break;
                    }
            }
            if (g_record && !rec) {
                g_record = 0;
                char name[64];
                const std::time_t now = std::time(nullptr);
                std::strftime(name, sizeof name, "rec-%Y%m%d-%H%M%S", std::localtime(&now));
                const std::string dir = recordings_dir();
                std::string e;
                if (!start_recording(dir + "/" + name, e)) std::fprintf(stderr, "%s\n", e.c_str());
            }
            if (rec) {   // about 80 MB/s; dark frames double that, color frames add 70 MB/s
                const bool due = record_hz <= 0 || tmin >= rec_next_ns;   // --record-hz skips the sets between
                if (due && record_hz > 0) rec_next_ns = tmin + uint64_t(1e9 / record_hz) - 5'000'000;
                if ((mono_ns() - rec_start) / 1e9 >= record_for) {
                    write_rec_sides();
                    const size_t n = rec->written(), d = rec->dropped();
                    rec.reset();   // writes out what's queued
                    std::printf("recording done: %zu sets, %zu dropped\n", n, d);
                    std::fflush(stdout);
                    if (!track) break;
                } else if (due && full) {   // a set without the uppers isn't recorded
                    for (auto &[name, i] : dark) {   // the newest dark and color frames, as they are
                        fh_ring_slot_t meta;
                        const uint64_t n = ring.latest(i);
                        const auto &c = ring.camera(i);
                        if (n && ring.read(i, n, pixels[name + "#rec"], &meta))
                            frames.push_back({name, pixels[name + "#rec"].data(), c.width, c.height, meta.capture_ns,
                                              meta.dqbuf_ns});
                    }
                    rec->add(frames);
                }
            }
            if (!track && rec && status > 0 && (mono_ns() - t_status) / 1e9 >= status) {
                std::printf("%5.1fs  recorded %zu sets, dropped %zu\n", (mono_ns() - start) / 1e9, rec->written(), rec->dropped());
                std::fflush(stdout);
                t_status = mono_ns();
            }
            if (!track) continue;
            if (tmin < next_ns) {   // not needed yet at the current rate
                ++passed_by;
                continue;
            }
            if (!use_mono) images.clear();            // colour only, driven by mono while recording
            if (use_color && color_pair(raw_off, true, images)) ++color_steps;
            if (images.empty()) continue;
        } else {
            // colour only: a new pair of colour frames
            for (auto &[name, i] : index) {   // keep the mono cameras' delay current
                fh_ring_slot_t meta;
                const uint64_t n = ring.latest(i);
                if (n && ring.meta(i, n, &meta)) {
                    const double delay = double(int64_t(meta.dqbuf_ns) - (int64_t(meta.capture_ns) - raw_off));
                    mono_delay_ns = mono_delay_ns < 0 ? delay : mono_delay_ns + 0.02 * (delay - mono_delay_ns);
                }
                break;
            }
            const uint64_t t = color_pair(raw_off, false, images);
            if (!t) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            if (t < next_ns) {   // not needed yet: pass it by without copying
                ++passed_by;
                for (auto &[name, i] : color) last[name] = ring.latest(i);
                continue;
            }
            if (!color_pair(raw_off, true, images)) continue;
            tmin = t, ++color_steps;
            for (auto &[name, i] : color) {
                fh_ring_slot_t meta;
                if (ring.meta(i, last[name], &meta)) dq = std::max(dq, meta.dqbuf_ns);
            }
        }

        // the gate sees every hand, held back or not (Tracker::published)
        const auto hands = tracker.published(gate.filter(tracker.step(images, int64_t(tmin)), int64_t(tmin)));
        for (const std::string &line : gate.log) std::printf("gate: %s\n", line.c_str());
        gate.log.clear();
        const uint64_t capture = uint64_t(int64_t(tmin) - raw_off);   // CLOCK_MONOTONIC
        const std::vector<Seen> views = tracker.views_now();
        std::vector<Seen> side_views;   // the tracker's views, plus the side check's own looks
        if (checking) {
            side_views = views;
            for (Seen &v : side_check.probe(nets, pool, images, views, int64_t(tmin))) side_views.push_back(v);
        }
        if (checking && side_check.add(side_views, int64_t(tmin)) > 0) {
            const SideCheck::Verdict v = side_check.verdict();
            if (v != SideCheck::Undecided) side_verdict(v, mono_ns());
        }
        if (mono_ns() - t_sides > 2'000'000'000ull) write_sides();
        if (gestures_on) {
            // no grip begins on a hand holding a pinch (a drag: PinchParams::grip_takeover_s)
            std::vector<int> holding = pinch.holding(int64_t(capture)), held2 = middle.holding(int64_t(capture));
            holding.insert(holding.end(), held2.begin(), held2.end());
            grip.update(hands, views, int64_t(capture), holding);
            pinch.update(hands, views, int64_t(capture), grip.gripping(), middle.down());
            if (profile_pinch && !guest_wearer) read_verdicts(int64_t(capture));
            if (profile_pinch && !guest_wearer)
                for (int s = 0; s < 2; ++s) {
                    bool began = false, ended = false, lost = false;
                    for (const Pinch::Event &e : pinch.events)
                        if (e.side == s)
                            began = began || !std::strcmp(e.what, "begin"), ended = ended || !std::strcmp(e.what, "end"),
                            lost = lost || !std::strcmp(e.what, "lost");
                    // the distance the detector went by (fh_pinch_t::distance), while it has the hand
                    const fh_pinch_t &ps = pinch.side(s);
                    pinch_seen.update(s, int64_t(capture), ps.flags & FH_PINCH_TRACKED ? double(ps.distance) : -1.0,
                                      ps.flags & FH_PINCH_DOWN, began, ended, lost);
                }
            middle.update(hands, views, int64_t(capture), grip.gripping(), pinch.down());
        }
        if (gestures_on && gesture_log && capture - t_glog >= 100'000'000) {
            t_glog = capture;
            for (int k = 0; k < 2; ++k)
                if (pinch.world_d[k] >= 0)
                    std::printf("gesture %s d world %.3f tri %.3f palm-down %.2f curl %.2f%s\n", k ? "right" : "left ",
                                pinch.world_d[k], pinch.tri_d[k], pinch.palm_down[k], grip.curl[k],
                                pinch.side(k).flags & FH_PINCH_DOWN ? " PINCH" : grip.side(k).flags & FH_PINCH_DOWN ? " GRIP" : "");
        }
        // a gesture down or closing gets the full rate, even while the palm holds still
        // and so does a reader that asks for it (want-hz)
        next_ns = tmin + uint64_t((std::min({tracker.interval(),
                                             pinch.engaged() || middle.engaged() || grip.engaged() ? 1 / max_hz : 1.0,
                                             want_hz > 0 ? 1 / want_hz : 1.0}) -
                                   0.005) * 1e9);
        if (publish) pub.write(hands, capture);
        if (publish && gestures_on) gestures.write(pinch, grip, capture, &middle);
        if (flags)
            flags->add(int64_t(tmin), int64_t(capture), -1, images, views,
                       output_json(hands, gestures_on ? &pinch : nullptr, gestures_on ? &middle : nullptr, gestures_on ? &grip : nullptr));
        for (const Pinch::Event &e : grip.events)
            std::printf("grip  %s %-5s curl %.2f at %+.3f %+.3f %+.3f\n", e.side ? "right" : "left ", e.what, e.distance,
                        e.point[0], e.point[1], e.point[2]);
        for (const Pinch::Event &e : pinch.events)
            std::printf("pinch %s %-5s d %.3f m at %+.3f %+.3f %+.3f\n", e.side ? "right" : "left ", e.what, e.distance,
                        e.point[0], e.point[1], e.point[2]);
        for (const Pinch::Event &e : middle.events)
            std::printf("middle pinch %s %-5s d %.3f m at %+.3f %+.3f %+.3f\n", e.side ? "right" : "left ", e.what,
                        e.distance, e.point[0], e.point[1], e.point[2]);
        lat.push_back((mono_ns() - dq) / 1e6);
        hands_sum += double(hands.size());
        bool on_left = false, on_right = false;   // by where the wrist is, not the model's label
        for (const Hand *h : hands) {
            if (h->residual >= 0) resid_sum += h->residual * 1000, ++resid_n;
            (h->pts[0][0] < 0 ? on_left : on_right) = true;
        }
        left_sets += on_left, right_sets += on_right, both_sets += on_left && on_right;

        const uint64_t now = mono_ns();
        if ((now - t_guest) / 1e9 >= kGuestCheckS) check_wearer(), t_guest = now;
        if ((now - t_profile) / 1e9 >= kProfileSaveS) save_profile(false), t_profile = now;
        if (status > 0 && (now - t_status) / 1e9 >= status) {
            const double dt = (now - t_status) / 1e9, cpu1 = cpu_seconds();
            const Stats &s = tracker.stats;
            std::sort(lat.begin(), lat.end());
            std::printf("%5.1fs %4.1f sets/s  hands %.2f views %zu  palm %3d calls %4.1f ms/batch  hand %3d calls %4.1f ms/batch  "
                        "step %4.1f ms  latency %4.1f ms  resid %.1f mm  fit %.0f us  CPU %3.0f%%\n",
                        (now - start) / 1e9, s.sets / dt, s.sets ? hands_sum / s.sets : 0, tracker.views(), s.palm_calls,
                        s.palm_batches ? s.palm_ms / s.palm_batches : 0, s.hand_calls,
                        s.hand_batches ? s.hand_ms / s.hand_batches : 0, s.sets ? s.step_ms / s.sets : 0,
                        lat.empty() ? 0 : lat[lat.size() / 2], resid_n ? resid_sum / resid_n : 0,
                        tracker.skeleton().fits ? tracker.skeleton().us_total / tracker.skeleton().fits : 0.0,
                        100 * (cpu1 - cpu0) / dt);
            tracker.skeleton().fits = 0, tracker.skeleton().us_total = 0;
            if (npu)
                std::printf("        npu %s: %d landmark calls, %d on the CPU, %d requests (%s), %d failures%s%s\n",
                            npu_session->connected() ? "connected" : "not connected", s.npu_calls, s.npu_fallbacks,
                            npu->times.requests, npu->times.summary().c_str(), npu_session->failures,
                            npu_session->last_error().empty() ? "" : "; last: ", npu_session->last_error().c_str());
            if (quest_features)
                std::printf("        npu quest backbone: %d requests (%s), %d views on the NPU, %d on the CPU\n",
                            quest_features->times.requests, quest_features->times.summary().c_str(),
                            quest->stats.npu_views, quest->stats.cpu_views);
            if (npu_detector)
                std::printf("        npu detector: %d cameras searched (%.2f ms of the steps each), %d searches on the CPU tiles, %d requests (%s)\n",
                            s.det_rounds, s.det_rounds ? s.det_ms / s.det_rounds : 0.0, s.det_fallbacks,
                            npu_detector->times.requests, npu_detector->times.summary().c_str());
            if (!color.empty())
                std::printf("        cameras %s%s: colour frames at %.1f (bright at %.0f, dim under %.0f), ambient IR %.1f, "
                            "%d steps with colour, colour placed %.1f ms after capture\n",
                            cams_name(mode), switching ? " (auto)" : "", light.level, light.on, light.off, ambient(),
                            color_steps, mono_delay_ns / 1e6);
            // sets/s under the cameras' rate (ft-camd's status) with few passed by: steps ran late, not the rate rule
            std::printf("        rate: %d camera sets passed by (fast hands %.0f Hz, slow %.0f, none 5)\n", passed_by,
                        max_hz, full_rate ? max_hz : max_hz / 2);
            passed_by = 0;
            if (s.sets)
                std::printf("        sets with a hand: left %2.0f%% right %2.0f%% both %2.0f%%  views lost %d, handoff misses %d, "
                            "dups %d, splits %d  hands new %d merged %d forgotten %d, held back %d%s\n",
                            100.0 * left_sets / s.sets, 100.0 * right_sets / s.sets, 100.0 * both_sets / s.sets, s.lost,
                            s.handoff_miss, s.dups, s.splits, s.created, s.merged, s.forgotten, s.held_back,
                            !rec ? "" : ("  recorded " + std::to_string(rec->written()) + " dropped " +
                                         std::to_string(rec->dropped())).c_str());
            if (!follow.empty() && !follow_in_step && !upper_slack)
                std::printf("        upper cameras out of step with the side ones (met %.0f%% of sets lately): side pair alone\n",
                            100 * follow_rate);
            else if (!follow.empty() && !follow_in_step)
                std::printf("        upper cameras out of step with the side ones (met %.0f%% of sets lately): an upper frame "
                            "within %.1f ms joined %d of %d sets\n",
                            100 * follow_rate, upper_slack / 1e6, loose_joined, loose_sets);
            loose_sets = loose_joined = 0;
            if (flags) {
                const FlagBuffer::Stats fs = flags->stats();
                std::printf("        flag buffer: %zu sets, %zu crops (%zu ghosts) in %.1f MB, %.0f us a crop, %zu dropped, %zu flags written%s%s\n",
                            fs.sets, fs.crops, fs.ghosts, flags->bytes() / 1048576.0, fs.crop_calls ? fs.crop_us / fs.crop_calls : 0.0,
                            fs.dropped, fs.flags, fs.last_error.empty() ? "" : "; last error: ", fs.last_error.c_str());
            }
            if (checking)
                std::printf("        side cameras: %s, %s\n", side_round ? "checking the decision" : "deciding",
                            side_check.summary().c_str());
            if (profiling) {
                double tries = 0, finds = 0;
                for (const auto &[cam, stats] : tracker.tile_stats())
                    for (const profile::TileStat &t : stats) tries += t.tries, finds += t.finds;
                std::printf("        hand profile: size left %.2f right %.2f (new hands start at %.2f)  shape settled left %.0f%% "
                            "right %.0f%%  search %.0f finds in %.0f tries  pinches %.0f (this run: %d clicked, %d held back, %d unanswered; "
                            "begin under %.0f mm, dips under %.0f mm)  saved %d time(s)%s\n",
                            tracker.user_scale(0).value, tracker.user_scale(1).value, tracker.start_scale(),
                            100 * tracker.skeleton().calibration(0).settled(), 100 * tracker.skeleton().calibration(1).settled(),
                            finds, tries, pinch_seen.stat[0].tap_n() + pinch_seen.stat[1].tap_n(), pinch_seen.confirmed,
                            pinch_seen.refused, pinch_seen.unanswered, 1000 * pinch.params().begin_m,
                            1000 * pinch.params().dip_max_m, prof_saves, guest_wearer ? "  [different wearer: not saving]" : "");
            }
            if (gestures_on) {
                std::printf("        pinches: left %u right %u (held back, palm down: %d %d)  middle pinches: left %u right %u  "
                            "grips: left %u right %u",
                            pinch.side(0).begins, pinch.side(1).begins, pinch.held_back[0], pinch.held_back[1],
                            middle.side(0).begins, middle.side(1).begins, grip.side(0).begins, grip.side(1).begins);
                for (int k = 0; k < 2; ++k)
                    if (pinch.side(k).flags & FH_PINCH_TRACKED)
                        std::printf("  %s %s d %.3f curl %.2f", k ? "right" : "left",
                                    grip.side(k).flags & FH_PINCH_DOWN    ? "GRIP"
                                    : pinch.side(k).flags & FH_PINCH_DOWN ? "PINCH"
                                                                          : "open",
                                    pinch.side(k).distance, grip.curl[k]);
                std::printf("\n");
            }
            for (const Hand *h : hands)
                std::printf("        hand %d %-5s views %d wrist %+.3f %+.3f %+.3f m  scale %.2f  speed %.2f m/s\n", h->id,
                            h->right() ? "right" : "left", h->nviews, h->pts[0][0], h->pts[0][1], h->pts[0][2], h->scale,
                            h->speed);
            std::fflush(stdout);
            tracker.stats = Stats{};
            t_status = now, cpu0 = cpu1;
            lat.clear(), hands_sum = 0, resid_sum = 0, resid_n = 0, left_sets = right_sets = both_sets = 0;
            color_steps = 0;
        }
    }
    save_profile(true);   // before the exec below too: the next ft-hands starts from it
    if (flags) flags->finish(), flags->wait();
    if (!color.empty()) unlink(want_file.c_str());
    if (parked) unlink(hands_want_file.c_str());
    if (write_sides_file) unlink(sides_file.c_str());
    write_rec_sides();
    if (publish) pub.write({}, mono_ns());
    if (publish && gestures_on) {
        pinch.release(int64_t(mono_ns()));   // a drag in progress ends, as lost
        middle.release(int64_t(mono_ns()));
        grip.release(int64_t(mono_ns()));
        gestures.write(pinch, grip, mono_ns(), &middle);
    }
    // ft-camd stopped: a new one comes when XRService moves the cameras (a colour module hot plug)
    // or restarts. Wait for it here and start again on its cameras, rather than exit and wait out
    // the unit's RestartSec as well. Its ring is a new file (camd.c unlinks the old one).
    if (exit_code == 2 && publish && track && !g_stop) {
        rec.reset();   // writes out what's queued
        Ring next;
        ino_t next_ino = ring_st.st_ino;
        for (const uint64_t t = mono_ns(); !g_stop && mono_ns() - t < 15'000'000'000ull;
             std::this_thread::sleep_for(std::chrono::milliseconds(100))) {
            struct stat st;
            std::string e;
            if (next_ino == ring_st.st_ino && stat(ring_path.c_str(), &st) == 0 && st.st_ino != ring_st.st_ino &&
                next.open(ring_path.c_str(), e))
                next_ino = st.st_ino;
            if (next_ino != ring_st.st_ino && next.alive()) {
                std::printf("ft-camd is back: starting again on its cameras\n");
                std::fflush(stdout);
                execv("/proc/self/exe", argv);
                std::perror("execv /proc/self/exe");
                break;
            }
        }
    }
    return exit_code;
}
