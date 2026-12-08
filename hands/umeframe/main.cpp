// ft-hands-ume: UmeFrame-based experimental hand tracking daemon for Frametop ("Leeroy's experimental").
//
// Reads camera frames from ft-camd's shared-memory ring (/run/user/UID/frametop-hands/cam-ring),
// polls live Standing-universe HMD poses from OpenVR for room-space tracking and smoothing
// (PoweredOneEuroFilterV3), runs UmeTrack (split 96x96 encoder + head, CPU or Hexagon NPU) or
// drop-in Meta Quest 3 DPE/DET_V81/MGV32/EMM models, and publishes standard Frametop fh_hands_v4_t
// (/run/user/UID/frametop-hands/hands), fh_gestures_t (/run/user/UID/frametop-hands/gestures),
// and fh_calib_t (/run/user/UID/frametop-hands/calib).
#include "../../conf/ft_conf.h"
#include "../camd/fhring.h"
#include "../track/calib.h"
#include "../track/calibfile.h"
#include "../track/cpus.h"
#include "../track/npuserver.h"
#include "../track/park.h"
#include "../track/pidfile.h"
#include "backends/umetrack/umetrack_backend.h"
#include "bridge.h"
#include "vr_games.h"

#include <fcntl.h>
#include <openvr.h>
#include "../../conf/vrscene.h"
#include <sched.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

volatile std::sig_atomic_t g_stop = 0;

uint64_t mono_ns() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000ull + static_cast<uint64_t>(ts.tv_nsec);
}

int64_t raw_minus_mono_ns() {
    timespec a{}, r{}, b{};
    clock_gettime(CLOCK_MONOTONIC, &a);
    clock_gettime(CLOCK_MONOTONIC_RAW, &r);
    clock_gettime(CLOCK_MONOTONIC, &b);
    const int64_t ma = static_cast<int64_t>(a.tv_sec) * 1'000'000'000LL + a.tv_nsec;
    const int64_t mb = static_cast<int64_t>(b.tv_sec) * 1'000'000'000LL + b.tv_nsec;
    return static_cast<int64_t>(r.tv_sec) * 1'000'000'000LL + r.tv_nsec - (ma + mb) / 2;
}

double cpu_seconds() {
    rusage r{};
    getrusage(RUSAGE_SELF, &r);
    return r.ru_utime.tv_sec + r.ru_stime.tv_sec + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e6;
}

std::string run_dir() {
    const std::string dir = "/run/user/" + std::to_string(getuid()) + "/frametop-hands";
    mkdir(dir.c_str(), 0700);
    return dir;
}

std::string setting(const std::string& key) { return ft_conf::Setting(key.c_str(), ""); }

bool setting_number(const std::string& key, double& v) {
    const std::string t = setting(key);
    if (t.empty()) return false;
    double x = 0;
    if (!ft_conf_number(t.c_str(), &x)) return false;
    v = x;
    return true;
}

bool write_file(const std::string& path, const std::string& text) {
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    const bool ok = std::fputs(text.c_str(), f) >= 0;
    if (std::fclose(f) != 0 || !ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

// Standalone read-only view of ft-camd's camera ring (no ncnn dependency).
class CamRing {
public:
    ~CamRing() {
        if (map_) munmap(const_cast<uint8_t*>(map_), len_);
    }
    bool open(const char* path, std::string& err) {
        const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) return err = std::string(path) + ": " + std::strerror(errno), false;
        struct stat st{};
        fstat(fd, &st);
        len_ = static_cast<size_t>(st.st_size);
        void* m = len_ >= sizeof(fh_ring_hdr_t) ? mmap(nullptr, len_, PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
        ::close(fd);
        if (m == MAP_FAILED) return err = std::string(path) + ": can't map it", false;
        map_ = static_cast<const uint8_t*>(m);
        hdr_ = reinterpret_cast<const fh_ring_hdr_t*>(map_);
        if (std::memcmp(hdr_->magic, FH_RING_MAGIC, 8) || hdr_->version != FH_RING_VERSION || hdr_->file_bytes > len_)
            return err = std::string(path) + " is not an ft-camd ring", false;
        return true;
    }
    bool alive() const {
        const uint64_t hb = __atomic_load_n(&hdr_->heartbeat_ns, __ATOMIC_ACQUIRE);
        return hb && mono_ns() - hb < 1'000'000'000ull;
    }
    int64_t writer_pid() const { return hdr_->writer_pid; }
    int cameras() const { return static_cast<int>(hdr_->ncams); }
    const fh_ring_cam_t& camera(int i) const { return hdr_->cams[i]; }
    uint64_t latest(int i) const { return __atomic_load_n(&hdr_->cams[i].latest, __ATOMIC_ACQUIRE); }
    bool meta(int i, uint64_t n, fh_ring_slot_t* out) const {
        const fh_ring_cam_t& c = hdr_->cams[i];
        if (!n || c.slot_offset + c.nslots * c.slot_bytes > len_) return false;
        const uint8_t* slot = map_ + c.slot_offset + (n % c.nslots) * c.slot_bytes;
        const auto* s = reinterpret_cast<const fh_ring_slot_t*>(slot);
        const uint64_t seq = __atomic_load_n(&s->seq, __ATOMIC_ACQUIRE);
        if (seq != 2 * n + 2) return false;
        std::memcpy(out, slot, sizeof(*out));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        return __atomic_load_n(&s->seq, __ATOMIC_RELAXED) == seq;
    }
    bool read(int i, uint64_t n, std::vector<uint8_t>& out, fh_ring_slot_t* meta_out) const {
        const fh_ring_cam_t& c = hdr_->cams[i];
        if (!n || c.slot_offset + c.nslots * c.slot_bytes > len_) return false;
        const uint8_t* slot = map_ + c.slot_offset + (n % c.nslots) * c.slot_bytes;
        const auto* s = reinterpret_cast<const fh_ring_slot_t*>(slot);
        const uint64_t seq = __atomic_load_n(&s->seq, __ATOMIC_ACQUIRE);
        if (seq != 2 * n + 2) return false;
        std::memcpy(meta_out, slot, sizeof(*meta_out));
        out.resize(static_cast<size_t>(c.width) * c.height);
        for (uint32_t y = 0; y < c.height; ++y)
            std::memcpy(out.data() + static_cast<size_t>(y) * c.width,
                        slot + sizeof(fh_ring_slot_t) + static_cast<size_t>(y) * c.stride, c.width);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        return __atomic_load_n(&s->seq, __ATOMIC_RELAXED) == seq;
    }

private:
    const uint8_t* map_ = nullptr;
    const fh_ring_hdr_t* hdr_ = nullptr;
    size_t len_ = 0;
};

// Same camera identification logic as hands/track/main.cpp.
std::map<int, std::string> cameras_from_xrservice_log() {
    static const char* const names[] = {"slam_left", "slam_right", "upper_left", "upper_right"};
    const char* home = std::getenv("HOME");
    std::ifstream in(std::string(home ? home : "") + "/.local/share/Steam/logs/xrservice.txt");
    const std::string key = "TrackingCameraInit: index: ", found_key = "Found camera '";
    std::map<int, std::pair<int, std::string>> init;
    std::map<std::string, std::string> name_of;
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
    for (auto& [index, ns] : init) {
        const auto it = name_of.find(ns.second);
        const bool known = it != name_of.end() &&
                           std::find(std::begin(names), std::end(names), it->second) != std::end(names);
        out[ns.first] = known ? it->second : names[index];
    }
    return out;
}

const char* camera_for_pipe(int node) {
    char path[64], name[64] = "";
    std::snprintf(path, sizeof(path), "/sys/class/video4linux/video%d/name", node);
    std::ifstream f(path);
    f.getline(name, sizeof(name));
    if (!std::strcmp(name, "msm_vfe3_video0")) return "slam_right";
    if (!std::strcmp(name, "msm_vfe4_video0")) return "slam_left";
    if (!std::strcmp(name, "msm_vfe2_video0")) return "upper_left";
    if (!std::strcmp(name, "msm_vfe2_video1")) return "upper_right";
    return nullptr;
}

fht::CameraCalibration to_fht_calib(const Camera& c) {
    fht::CameraCalibration out;
    out.name = c.name;
    out.width = c.width;
    out.height = c.height;
    out.calibrated = true;
    out.kb4.fx = c.fx;
    out.kb4.fy = c.fy;
    out.kb4.cx = c.cx;
    out.kb4.cy = c.cy;
    for (int i = 0; i < 4; ++i) out.kb4.k[i] = c.k[i];
    const fht::Vec3 x{float(c.R[0][0]), float(c.R[1][0]), float(c.R[2][0])};
    const fht::Vec3 y{float(c.R[0][1]), float(c.R[1][1]), float(c.R[2][1])};
    const fht::Vec3 z{float(c.R[0][2]), float(c.R[1][2]), float(c.R[2][2])};
    out.head_from_camera.position = {float(c.origin[0]), float(c.origin[1]), float(c.origin[2])};
    out.head_from_camera.orientation = fht::quat_from_basis(x, y, z);
    return out;
}

// Polls OpenVR Standing-universe HMD poses, scene app state (VR game / Steam Link / none),
// dashboard visibility, and physical controller poses on a background thread.
class HeadPosePoller {
public:
    explicit HeadPosePoller(bool enable) : enabled_(enable) {
        if (enabled_) thread_ = std::thread([this] { run(); });
    }
    ~HeadPosePoller() {
        stop_.store(true);
        if (thread_.joinable()) thread_.join();
    }
    bool lookup(int64_t capture_ns, fht::Pose& out) const {
        if (!enabled_) return false;
        std::lock_guard<std::mutex> lk(mu_);
        return hist_.at(capture_ns, out);
    }
    bool connected() const { return connected_.load(); }
    fht::vrgames::VrScene scene() const { return static_cast<fht::vrgames::VrScene>(scene_.load()); }
    bool dashboard_visible() const { return dashboard_visible_.load(); }
    void controllers(fht::vrgames::LocalControllerPose out[2]) const {
        std::lock_guard<std::mutex> lk(mu_);
        out[0] = ctl_[0];
        out[1] = ctl_[1];
    }

private:
    static fht::Pose pose_from_hmd(const vr::HmdMatrix34_t& m) {
        const fht::Vec3 x{m.m[0][0], m.m[1][0], m.m[2][0]};
        const fht::Vec3 y{m.m[0][1], m.m[1][1], m.m[2][1]};
        const fht::Vec3 z{m.m[0][2], m.m[1][2], m.m[2][2]};
        return {{m.m[0][3], m.m[1][3], m.m[2][3]}, fht::quat_from_basis(x, y, z)};
    }

    static bool is_virtual_hand_or_pointer(vr::IVRSystem* sys, uint32_t idx) {
        char type[96] = "", serial[96] = "";
        sys->GetStringTrackedDeviceProperty(idx, vr::Prop_ControllerType_String, type, sizeof(type));
        sys->GetStringTrackedDeviceProperty(idx, vr::Prop_SerialNumber_String, serial, sizeof(serial));
        return std::strcmp(type, "ft_pointer") == 0 || std::strncmp(serial, "FHT-HAND", 8) == 0;
    }

    void run() {
        vr::IVRSystem* sys = nullptr;
        uint64_t t_scene = 0, t_ctl_scan = 0;
        uint32_t ctl_idx[2] = {vr::k_unTrackedDeviceIndexInvalid, vr::k_unTrackedDeviceIndexInvalid};
        while (!stop_.load()) {
            if (!sys) {
                vr::EVRInitError err = vr::VRInitError_None;
                sys = vr::VR_Init(&err, vr::VRApplication_Background);
                if (!sys || err != vr::VRInitError_None) {
                    sys = nullptr;
                    connected_.store(false);
                    scene_.store(static_cast<uint8_t>(fht::vrgames::VrScene::None));
                    dashboard_visible_.store(false);
                    for (int i = 0; i < 20 && !stop_.load(); ++i)
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    continue;
                }
                connected_.store(true);
                t_scene = t_ctl_scan = 0;
                ctl_idx[0] = ctl_idx[1] = vr::k_unTrackedDeviceIndexInvalid;
                std::printf("ft-hands-ume: OpenVR connected (room-space HMD tracking active)\n");
                std::fflush(stdout);
            }
            vr::VREvent_t ev{};
            bool quit = false;
            while (sys->PollNextEvent(&ev, sizeof(ev))) {
                if (ev.eventType == vr::VREvent_Quit) {
                    sys->AcknowledgeQuit_Exiting();
                    quit = true;
                }
            }
            if (quit) {
                vr::VR_Shutdown();
                sys = nullptr;
                connected_.store(false);
                scene_.store(static_cast<uint8_t>(fht::vrgames::VrScene::None));
                dashboard_visible_.store(false);
                continue;
            }
            const uint64_t now_ns = mono_ns();
            if (now_ns - t_scene > 250'000'000ull) {
                t_scene = now_ns;
                fht::vrgames::VrScene sc = fht::vrgames::VrScene::None;
                if (vr::VRApplications()) {
                    const ftscene::Kind k = ftscene::Classify();
                    sc = k == ftscene::Kind::Game   ? fht::vrgames::VrScene::Game
                         : k == ftscene::Kind::Link ? fht::vrgames::VrScene::Link
                                                    : fht::vrgames::VrScene::None;
                }
                scene_.store(static_cast<uint8_t>(sc));
                const bool dash = vr::VROverlay() ? vr::VROverlay()->IsDashboardVisible() : false;
                dashboard_visible_.store(dash);
            }
            if (now_ns - t_ctl_scan > 1'000'000'000ull) {
                t_ctl_scan = now_ns;
                uint32_t found[2] = {vr::k_unTrackedDeviceIndexInvalid, vr::k_unTrackedDeviceIndexInvalid};
                for (uint32_t i = 1; i < vr::k_unMaxTrackedDeviceCount; ++i) {
                    if (sys->GetTrackedDeviceClass(i) != vr::TrackedDeviceClass_Controller) continue;
                    if (is_virtual_hand_or_pointer(sys, i)) continue;
                    const vr::ETrackedControllerRole r = sys->GetControllerRoleForTrackedDeviceIndex(i);
                    if (r == vr::TrackedControllerRole_LeftHand) found[0] = i;
                    else if (r == vr::TrackedControllerRole_RightHand) found[1] = i;
                }
                ctl_idx[0] = found[0];
                ctl_idx[1] = found[1];
            }
            vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount]{};
            sys->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0.0f, poses,
                                                 vr::k_unMaxTrackedDeviceCount);
            const auto& hmd = poses[vr::k_unTrackedDeviceIndex_Hmd];
            fht::vrgames::LocalControllerPose lc[2];
            for (int s = 0; s < 2; ++s) {
                if (ctl_idx[s] < vr::k_unMaxTrackedDeviceCount) {
                    const auto& c = poses[ctl_idx[s]];
                    if (c.bDeviceIsConnected && c.bPoseIsValid) {
                        const auto& m = c.mDeviceToAbsoluteTracking.m;
                        lc[s].valid = true;
                        lc[s].pos = {m[0][3], m[1][3], m[2][3]};
                        lc[s].dir = {m[0][2], m[1][2], m[2][2]};
                        lc[s].vel = {c.vVelocity.v[0], c.vVelocity.v[1], c.vVelocity.v[2]};
                    }
                }
            }
            {
                std::lock_guard<std::mutex> lk(mu_);
                if (hmd.bPoseIsValid) {
                    hist_.add(static_cast<int64_t>(now_ns), pose_from_hmd(hmd.mDeviceToAbsoluteTracking));
                }
                ctl_[0] = lc[0];
                ctl_[1] = lc[1];
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (sys) {
            vr::VR_Shutdown();
            connected_.store(false);
        }
    }

    bool enabled_ = false;
    std::atomic<bool> stop_{false};
    std::atomic<bool> connected_{false};
    std::atomic<uint8_t> scene_{0};
    std::atomic<bool> dashboard_visible_{false};
    mutable std::mutex mu_;
    fht::bridge::UmeHeadHistory hist_;
    fht::vrgames::LocalControllerPose ctl_[2];
    std::thread thread_;
};

// If launched via ft-hands (HANDS_MODEL=leeroy-exp) and local UmeFrame models are missing,
// hand back cleanly to ft-hands so the wearer doesn't lose hand tracking.
[[noreturn]] void fallback_to_ft_hands_or_exit(char** argv, const std::string& reason) {
    std::fprintf(stderr, "ft-hands-ume: %s\n", reason.c_str());
    const char* ok = std::getenv("FT_HANDS_FALLBACK_OK");
    const char* orig = std::getenv("FT_HANDS_ORIG_BIN");
    if (ok && std::string(ok) == "1" && orig && *orig && access(orig, X_OK) == 0) {
        std::fprintf(stderr, "ft-hands-ume: falling back to %s\n", orig);
        std::fflush(stderr);
        setenv("FT_HANDS_NO_UME", "1", 1);
        unsetenv("FT_HANDS_FALLBACK_OK");
        execv(orig, argv);
        std::perror("execv fallback ft-hands");
    }
    std::exit(1);
}

}  // namespace

int main(int argc, char** argv) {
    prctl(PR_SET_NAME, "ft-hands-ume", 0, 0, 0);

    double seconds = 0.0, status = 5.0;
    int threads = 2, niceness = 5;
    bool publish = true, gestures_on = true, use_openvr = true;
    std::string pidfile;
    std::string ring_path = "/run/user/" + std::to_string(getuid()) + "/" FH_RING_NAME;
    std::string models_root = setting("HANDS_UME_MODELS");
    std::string model_pref = setting("HANDS_UME_MODEL");
    if (model_pref.empty()) model_pref = "auto";
    std::string smooth_preset = setting("HANDS_UME_SMOOTH");
    if (smooth_preset.empty()) smooth_preset = "vr";
    std::string npu_dir = npu_dir_setting(setting("HANDS_NPU"));
    std::string sides_mode = setting("HANDS_SWAP_SIDES");
    if (sides_mode.empty()) sides_mode = "auto";
    bool profile_on = setting("HANDS_PROFILE") != "0";
    std::string profile_path = fht::bridge::default_profile_path();

    std::vector<int> cpus = {5, 6, 7};
    if (const auto c = parse_cpus(setting("HANDS_CPUS").c_str()); !c.empty()) cpus = c;

    double max_hz = 30.0;
    if (!setting_number("HANDS_UME_MAX_HZ", max_hz)) {
        // Default 30 Hz on CPU (keeps ~14 ms 2-hand budget comfortable); allow explicit HANDS_UME_MAX_HZ up to 120.
        double global_hz = 30.0;
        if (setting_number("HANDS_MAX_HZ", global_hz)) max_hz = std::min(global_hz, 30.0);
    }
    max_hz = std::clamp(max_hz, 10.0, 120.0);
    double ume_threads = threads;
    if (setting_number("HANDS_UME_THREADS", ume_threads)) threads = std::clamp(static_cast<int>(ume_threads), 1, 4);

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const bool more = i + 1 < argc;
        if (a == "--seconds" && more) seconds = std::atof(argv[++i]);
        else if (a == "--threads" && more) threads = std::clamp(std::atoi(argv[++i]), 1, 4);
        else if (a == "--status" && more) status = std::atof(argv[++i]);
        else if (a == "--models" && more) models_root = argv[++i];
        else if (a == "--model" && more) model_pref = argv[++i];
        else if (a == "--smooth" && more) smooth_preset = argv[++i];
        else if (a == "--npu" && more) npu_dir = npu_dir_setting(argv[++i]);
        else if (a == "--nice" && more) niceness = std::atoi(argv[++i]);
        else if (a == "--no-publish") publish = false;
        else if (a == "--no-gestures") gestures_on = false;
        else if (a == "--no-openvr") use_openvr = false;
        else if (a == "--ring" && more) ring_path = argv[++i];
        else if (a == "--pidfile" && more) pidfile = argv[++i];
        else if (a == "--swap-sides") sides_mode = "1";
        else if (a == "--sides" && more) sides_mode = argv[++i];
        else if (a == "--max-hz" && more) max_hz = std::clamp(std::atof(argv[++i]), 10.0, 120.0);
        else if (a == "--profile" && more) {
            profile_path = argv[++i];
            profile_on = profile_path != "0";
        } else if (a == "--cpus" && more) {
            cpus = parse_cpus(argv[++i]);
            if (cpus.empty()) cpus = {5, 6, 7};
        } else if (a == "--help" || a == "-h") {
            std::printf("usage: %s [--status S] [--pidfile PATH] [--ring PATH] [--models DIR]\n"
                        "          [--model auto|int8|float|meta_int8|meta] [--smooth vr|mr|fmm|off]\n"
                        "          [--threads N] [--max-hz N] [--npu DIR|0] [--no-openvr]\n"
                        "          [--no-publish] [--no-gestures] [--sides auto|0|1] [--cpus 5,6,7]\n"
                        "          [--nice N] [--seconds N] [--profile PATH|0]\n",
                        argv[0]);
            return 0;
        }
        // Ignore unknown ft-hands flags cleanly when exec'd with ft-hands's argv.
    }

    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (nice(niceness) < 0) std::perror("nice");
    std::signal(SIGINT, [](int) { g_stop = 1; });
    std::signal(SIGTERM, [](int) { g_stop = 1; });

    struct PidfileGuard {
        std::string path;
        ~PidfileGuard() {
            if (!path.empty()) pidfile_remove(path);
        }
    } pid_guard;
    if (!pidfile.empty()) {
        if (pidfile_write(pidfile)) pid_guard.path = pidfile;
        else std::fprintf(stderr, "ft-hands-ume: --pidfile %s: can't write it\n", pidfile.c_str());
    }

    const fht::bridge::UmeModelLayout layout = fht::bridge::resolve_ume_models(models_root, model_pref);
    if (!layout.ok) fallback_to_ft_hands_or_exit(argv, layout.error);

    std::string err;
    std::map<std::string, Camera> calib;
    CamRing ring;
    if (!load_calibration(calib, err) || !ring.open(ring_path.c_str(), err)) {
        std::fprintf(stderr, "ft-hands-ume: %s\n", err.c_str());
        return 1;
    }
    if (!ring.alive()) {
        std::fprintf(stderr, "ft-hands-ume: ft-camd isn't running (no heartbeat)\n");
        return 1;
    }

    // Identify mono IR tracking cameras on the ring (same rule as ft-hands).
    std::map<std::string, int> index;
    std::map<std::string, Camera> used;
    const std::map<int, std::string> by_log = cameras_from_xrservice_log();
    const char* named_by = by_log.empty() ? "capture pipe" : "XRService's log";
    for (int i = 0; i < ring.cameras(); ++i) {
        const fh_ring_cam_t& rc = ring.camera(i);
        if (rc.flags & (FH_CAM_COLOR | FH_CAM_DARK)) continue;
        const auto it = by_log.find(rc.node);
        const char* name = rc.node < 0       ? rc.name
                           : !by_log.empty() ? (it == by_log.end() ? nullptr : it->second.c_str())
                                             : camera_for_pipe(rc.node);
        if (!name || !calib.count(name)) continue;
        if (int(rc.width) != calib[name].width || int(rc.height) != calib[name].height) continue;
        if (!index.count(name)) {
            index[name] = i;
            used[name] = calib[name];
        }
    }
    if (index.empty()) {
        std::fprintf(stderr, "ft-hands-ume: no calibrated mono cameras found on ring\n");
        return 1;
    }
    const bool have_sides = index.count("slam_left") && index.count("slam_right");
    const bool names_swapped = sides_mode == "1";
    if (names_swapped && have_sides) std::swap(index["slam_left"], index["slam_right"]);

    // Build CameraRig for UmeTrackBackend in deterministic camera order.
    fht::CameraRig rig;
    std::map<std::string, int> rig_index;
    for (const auto& [name, ring_i] : index) {
        (void)ring_i;
        rig_index[name] = static_cast<int>(rig.cameras.size());
        rig.cameras.push_back(to_fht_calib(used[name]));
    }

    // Configure and initialize UmeTrackBackend (split or monolithic, CPU or NPU).
    fht::Config ucfg;
    ucfg.set("models_dir", layout.umetrack_dir);
    ucfg.set("umetrack_models", layout.umetrack_dir);
    ucfg.set("mediapipe_models", layout.mediapipe_dir);
    ucfg.set("umetrack_model", layout.model_mode);
    ucfg.set("umetrack_split", layout.split ? "1" : "0");
    ucfg.set("umetrack_threads", std::to_string(threads));
    // Honor optional UmeFrame config file ~/.config/frametop-umeframe.conf for power users.
    const char* home_env = std::getenv("HOME");
    if (home_env && *home_env) {
        const std::string extra_cfg = std::string(home_env) + "/.config/frametop-umeframe.conf";
        if (access(extra_cfg.c_str(), R_OK) == 0) {
            fht::Config user_cfg;
            if (user_cfg.load(extra_cfg)) {
                // Keep resolved model paths unless user explicitly overrode them.
                ucfg.load(extra_cfg);
                if (!user_cfg.has("umetrack_models")) ucfg.set("umetrack_models", layout.umetrack_dir);
                if (!user_cfg.has("mediapipe_models")) ucfg.set("mediapipe_models", layout.mediapipe_dir);
                if (!user_cfg.has("umetrack_model")) ucfg.set("umetrack_model", layout.model_mode);
            }
        }
    }

    auto ume_handle = fht::make_umetrack_handle(npu_dir);
    fht::bridge::UmeHandProfile prof;
    if (profile_on && fht::bridge::load_profile(profile_path, prof)) {
        ume_handle->seed_profile(prof.scale, prof.digits, prof.shape_applied);
        std::printf("ft-hands-ume: loaded hand profile %s (scale %.2f, shape %s)\n", profile_path.c_str(), prof.scale,
                    prof.shape_applied ? "settled" : "sizing");
    }
    if (!ume_handle->backend().init(rig, ucfg, err)) {
        fallback_to_ft_hands_or_exit(argv, "backend init failed: " + err);
    }

    fht::bridge::UmeHandPublisher pub;
    fht::bridge::GestureConfig gcfg;
    if (double fc = gcfg.fist_curl; setting_number("HANDS_PINCH_FIST_CURL", fc)) gcfg.fist_curl = static_cast<float>(fc);
    if (double gt = gcfg.grip_takeover_s; setting_number("HANDS_GRIP_TAKEOVER_S", gt)) gcfg.grip_takeover_s = gt;
    fht::bridge::UmeGestureTracker gestures(gcfg);
    fht::bridge::UmeGesturePublisher gpub;
    if (publish) {
        if (!pub.open(run_dir(), err)) {
            std::fprintf(stderr, "ft-hands-ume: %s\n", err.c_str());
            return 1;
        }
        if (gestures_on) {
            if (!gpub.open(run_dir(), gestures, err)) {
                std::fprintf(stderr, "ft-hands-ume: %s\n", err.c_str());
                return 1;
            }
        } else {
            unlink((run_dir() + "/gestures").c_str());
        }
    }

    CalibPublisher calib_pub;
    if (publish) {
        std::string cerr;
        if (calib_pub.open(run_dir(), cerr)) {
            std::vector<CalibCam> cc;
            for (const auto& [name, ring_i] : index)
                cc.push_back({name, ring_i, ring.camera(ring_i).node, used[name]});
            calib_pub.write(cc, ring.writer_pid(), mono_ns());
        }
    }

    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c : cpus) CPU_SET(c, &set);
    if (sched_setaffinity(0, sizeof(set), &set) < 0) std::perror("sched_setaffinity");

    std::printf("ft-hands-ume: cameras (by %s):", named_by);
    for (const auto& [name, i] : index) std::printf(" %s=video%d", name.c_str(), ring.camera(i).node);
    std::printf("  model: %s [%s]  smooth: %s  max %.0f Hz  threads %d  CPUs", layout.summary.c_str(),
                ume_handle->status_summary().c_str(), smooth_preset.c_str(), max_hz, threads);
    for (int c : cpus) std::printf(" %d", c);
    std::printf("\n");
    std::fflush(stdout);

    HeadPosePoller head_poller(use_openvr);
    fht::bridge::RoomHandSmoother smoother(smooth_preset);
    fht::vrgames::VrGamesStreamer vr_games;
    vr_games.configure(ucfg);
    auto reload_vr_games = [&] {
        const std::string v = setting("HANDS_VR_GAMES");
        const bool on = (v == "1" || v == "true" || v == "on" || v == "yes");
        const std::string pc_host = setting("HANDS_VR_GAMES_PC_HOST");
        vr_games.set_enabled(on && publish && use_openvr, pc_host.empty() ? "auto" : pc_host);
    };
    reload_vr_games();

    // Mono frame-set sync (exact same lead/follow logic as hands/track/main.cpp).
    std::vector<std::string> lead, follow;
    for (const auto& [name, i] : index)
        (!have_sides || name == "slam_left" || name == "slam_right" ? lead : follow).push_back(name);
    bool follow_in_step = true;
    double follow_rate = 1.0;
    uint64_t prev_t0 = 0, prev_t1 = 0;
    std::map<std::string, uint64_t> last;
    std::map<std::string, std::vector<uint8_t>> pixels;

    auto follow_frame = [&](int i, uint64_t t0, uint64_t t1, uint64_t after) -> uint64_t {
        uint64_t n = ring.latest(i);
        for (int k = 0; k < 4 && n > after; ++k, --n) {
            fh_ring_slot_t m{};
            if (!ring.meta(i, n, &m)) continue;
            if (m.capture_ns + 3'000'000ull < t1) break;
            if (m.capture_ns <= t0 + 3'000'000ull) return n;
        }
        return 0;
    };
    auto met_set = [&](int i, uint64_t t0, uint64_t t1) -> int {
        const uint64_t latest = ring.latest(i);
        for (uint64_t n = latest; n > 0 && latest - n < 4; --n) {
            fh_ring_slot_t m{};
            if (!ring.meta(i, n, &m)) return -1;
            if (m.capture_ns + 3'000'000ull < t1) return 0;
            if (m.capture_ns <= t0 + 3'000'000ull) return 1;
        }
        return -1;
    };
    auto note_step = [&](uint64_t t0, uint64_t t1) {
        int met = 1;
        if (!follow.empty() && prev_t1)
            for (const std::string& name : follow) met = std::min(met, met_set(index[name], prev_t0, prev_t1));
        if (!follow.empty() && prev_t1 && met >= 0) {
            follow_rate += 0.1 * (met - follow_rate);
            if (follow_in_step && follow_rate < 0.5) {
                follow_in_step = false;
                std::printf("ft-hands-ume: upper cameras out of step: tracking with side pair alone\n");
                std::fflush(stdout);
            } else if (!follow_in_step && follow_rate > 0.95) {
                follow_in_step = true;
                std::printf("ft-hands-ume: upper cameras back in step: tracking with all four\n");
                std::fflush(stdout);
            }
        }
        prev_t0 = t0, prev_t1 = t1;
    };

    // Parking / sides.json / want-hz setup.
    const std::string park_file = run_dir() + "/park";
    const std::string hands_want_file = run_dir() + "/hands-want";
    const std::string held_file = run_dir() + "/held";
    const std::string needed_file = run_dir() + "/needed";
    const std::string want_hz_file = run_dir() + "/want-hz";
    const std::string sides_file = run_dir() + "/sides.json";
    const char* xdg_run = std::getenv("XDG_RUNTIME_DIR");
    const std::string testbench_file =
        (xdg_run && *xdg_run ? std::string(xdg_run) : "/run/user/" + std::to_string(getuid())) +
        "/frametop-testbench/hands";
    struct stat ring_st{};
    stat(ring_path.c_str(), &ring_st);
    auto write_sides = [&] {
        if (!publish) return;
        write_file(sides_file,
                   "{\"pid\": " + std::to_string(getpid()) + ", \"ring_ino\": " + std::to_string(ring_st.st_ino) +
                       ", \"mode\": \"" + sides_mode + "\", \"state\": \"umeframe\", \"swapped\": " +
                       (names_swapped ? "true" : "false") + ", \"names_swapped\": " +
                       (names_swapped ? "true" : "false") + ", \"updated_ns\": " + std::to_string(mono_ns()) + "}\n");
    };
    write_sides();

    bool parked = false, lent = false, vr_gestures_suppressed = false;
    uint64_t t_park = 0, t_hands_want = 0, t_want_hz = 0, t_sides = 0, t_vr_cfg = mono_ns(), t_profile = mono_ns();
    double want_hz = 0.0;
    const uint64_t start_ns = mono_ns();
    uint64_t t_status = start_ns, next_ns = 0;
    double cpu0 = cpu_seconds();

    // Stable hand IDs per side (incremented whenever a side re-appears after disappearing).
    uint32_t next_id = 1;
    uint32_t side_id[2] = {0, 0};
    bool prev_tracked[2] = {false, false};

    int sets_done = 0, passed_by = 0, left_sets = 0, right_sets = 0;
    double step_ms_sum = 0.0;
    std::vector<double> lat_ms;
    int exit_code = 0;

    while (!g_stop && (seconds <= 0.0 || (mono_ns() - start_ns) / 1e9 < seconds)) {
        if (!ring.alive()) {
            std::fprintf(stderr, "ft-hands-ume: ft-camd stopped\n");
            exit_code = 2;
            break;
        }
        const uint64_t now_loop = mono_ns();
        if (publish && now_loop - t_vr_cfg > 1'000'000'000ull) {
            t_vr_cfg = now_loop;
            reload_vr_games();
        }
        if (publish && now_loop - t_park > 250'000'000ull) {
            t_park = now_loop;
            struct stat pst{};
            ParkInputs in;
            in.testbench = file_fresh(testbench_file);
            in.park = stat(park_file.c_str(), &pst) == 0;
            // Stay unparked during VR games when HANDS_VR_GAMES=1 even under HANDS_MODE=frametop.
            if (in.park && vr_games.peek(head_poller.scene(), head_poller.dashboard_visible()).unpark_for_game) {
                in.park = false;
            }
            in.held = file_fresh(held_file);
            in.needed = file_fresh(needed_file);
            const ParkState ps = park_decide(in);
            lent = ps.lent;
            if (ps.parked != parked) {
                parked = ps.parked;
                std::printf("ft-hands-ume: %s\n", parked ? "parked" : "unparked");
                std::fflush(stdout);
                if (parked) {
                    ume_handle->release_npu();
                    smoother.reset_all();
                    prev_tracked[0] = prev_tracked[1] = false;
                    pub.write({}, now_loop, now_loop, {}, false);
                    if (gestures_on) {
                        gestures.release(static_cast<int64_t>(now_loop));
                        gpub.write(gestures, now_loop, now_loop);
                    }
                    t_hands_want = 0;
                } else {
                    unlink(hands_want_file.c_str());
                    next_ns = 0;
                    if (gestures_on) gpub.end_left_down(now_loop);
                }
            }
        }
        if (parked) {
            if (!lent && now_loop - t_hands_want > 1'000'000'000ull) {
                t_hands_want = now_loop;
                write_file(hands_want_file, "0\n");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        if (now_loop - t_want_hz > 200'000'000ull) {
            t_want_hz = now_loop;
            want_hz = 0.0;
            struct stat st{};
            timespec rt{};
            clock_gettime(CLOCK_REALTIME, &rt);
            if (stat(want_hz_file.c_str(), &st) == 0 && st.st_uid == getuid() &&
                (rt.tv_sec - st.st_mtim.tv_sec) * 1e9 + (rt.tv_nsec - st.st_mtim.tv_nsec) < 1e9) {
                if (FILE* f = std::fopen(want_hz_file.c_str(), "r")) {
                    if (std::fscanf(f, "%lf", &want_hz) != 1 || !(want_hz > 0.0)) want_hz = 0.0;
                    want_hz = std::min(want_hz, max_hz);
                    std::fclose(f);
                }
            }
        }

        // Wait for a synchronized camera frame set.
        std::map<std::string, uint64_t> latest;
        bool ready = true;
        for (const std::string& name : lead) {
            latest[name] = ring.latest(index[name]);
            ready = ready && latest[name] > last[name];
        }
        if (!ready) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        uint64_t t0 = UINT64_MAX, t1 = 0, lead_dq = 0;
        bool met = true;
        for (const std::string& name : lead) {
            fh_ring_slot_t meta{};
            met = met && ring.meta(index[name], latest[name], &meta);
            if (met) {
                t0 = std::min(t0, meta.capture_ns);
                t1 = std::max(t1, meta.capture_ns);
                lead_dq = std::max(lead_dq, meta.dqbuf_ns);
            }
        }
        if (!met || t1 - t0 > 3'000'000ull) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        std::map<std::string, uint64_t> with;
        if (follow_in_step)
            for (const std::string& name : follow)
                if (const uint64_t n = follow_frame(index[name], t0, t1, last[name])) with[name] = n;
        if (follow_in_step && with.size() < follow.size() && mono_ns() < lead_dq + 8'000'000ull) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        if (t0 < next_ns) {
            ++passed_by;
            note_step(t0, t1);
            for (const std::string& name : lead) last[name] = latest[name];
            for (const auto& [name, n] : with) last[name] = n;
            continue;
        }
        for (const auto& [name, n] : with) latest[name] = n;

        const int64_t raw_off = raw_minus_mono_ns();
        uint64_t tmin = UINT64_MAX, tmax = 0, dq = 0;
        bool ok = true;
        fht::BackendInput bin;
        for (const auto& [name, n] : latest) {
            const int ri = index[name];
            fh_ring_slot_t meta{};
            ok = ok && ring.read(ri, n, pixels[name], &meta);
            if (!ok) break;
            const auto& c = ring.camera(ri);
            tmin = std::min(tmin, meta.capture_ns);
            tmax = std::max(tmax, meta.capture_ns);
            dq = std::max(dq, meta.dqbuf_ns);
            fht::CameraFrame cf;
            cf.camera_index = rig_index[name];
            cf.timestamp_ns = static_cast<int64_t>(meta.capture_ns) - raw_off;
            cf.width = static_cast<int>(c.width);
            cf.height = static_cast<int>(c.height);
            cf.stride = static_cast<int>(c.width);
            cf.data = pixels[name].data();
            bin.frames.push_back(cf);
        }
        if (!ok || tmax - tmin > 3'000'000ull) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        note_step(t0, t1);
        for (const auto& [name, n] : latest) last[name] = n;

        const uint64_t capture_ns = static_cast<uint64_t>(static_cast<int64_t>(tmin) - raw_off);
        for (auto& cf : bin.frames) cf.timestamp_ns = static_cast<int64_t>(capture_ns);

        fht::Pose head_pose{};
        const bool head_valid = head_poller.lookup(static_cast<int64_t>(capture_ns), head_pose);
        bin.head = head_pose;
        bin.head_valid = head_valid;

        const auto step_t0 = std::chrono::steady_clock::now();
        fht::BackendOutput bout = ume_handle->backend().process(bin);
        const double step_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - step_t0).count();
        step_ms_sum += step_ms;
        ++sets_done;

        fht::vrgames::LocalControllerPose ctl[2];
        head_poller.controllers(ctl);
        const fht::vrgames::VrGamesDecision vr_dec =
            vr_games.step(head_poller.scene(), head_poller.dashboard_visible(), bout, head_pose, head_valid,
                          static_cast<int64_t>(capture_ns), ctl);

        float prof_scale = 1.0f;
        std::array<float, 5> prof_digits{1, 1, 1, 1, 1};
        bool prof_settled = false;
        const bool have_prof = ume_handle->read_profile(prof_scale, prof_digits, prof_settled);

        std::vector<fht::bridge::HandSnapshot> snaps;
        fht::bridge::HandSnapshot by_side[2];
        const fht::bridge::HandSnapshot* ptrs[2] = {nullptr, nullptr};
        for (int s = 0; s < 2; ++s) {
            if (!bout.hands[s].tracked) {
                smoother.reset(s);
                prev_tracked[s] = false;
                continue;
            }
            if (!prev_tracked[s]) {
                side_id[s] = next_id++;
                prev_tracked[s] = true;
            }
            fht::HandState smoothed = smoother.filter(s, bout.hands[s], head_pose, head_valid);
            by_side[s] = {smoothed, side_id[s], have_prof};
            snaps.push_back(by_side[s]);
            ptrs[s] = &by_side[s];
            (s == 0 ? left_sets : right_sets)++;
        }

        if (gestures_on) {
            if (vr_dec.suppress_frametop_gestures) {
                if (!vr_gestures_suppressed) {
                    gestures.release(static_cast<int64_t>(capture_ns));
                    vr_gestures_suppressed = true;
                }
            } else {
                vr_gestures_suppressed = false;
                gestures.update(ptrs[0], ptrs[1], static_cast<int64_t>(capture_ns));
            }
        }
        const uint64_t pub_ns = mono_ns();
        if (publish) {
            pub.write(snaps, capture_ns, pub_ns, head_pose, head_valid);
            if (gestures_on) gpub.write(gestures, capture_ns, pub_ns);
        }
        lat_ms.push_back((pub_ns - dq) / 1e6);

        // Rate pacing: idle at 5 Hz when no hand is tracked, active at max_hz (or want_hz).
        const double target_hz =
            (snaps.empty() && ume_handle->backend().idle()) ? 5.0 : std::max(want_hz > 0.0 ? want_hz : max_hz, gestures.engaged() ? max_hz : 0.0);
        const double interval_s = 1.0 / std::clamp(target_hz, 5.0, max_hz);
        next_ns = tmin + static_cast<uint64_t>(std::max(0.0, interval_s - 0.005) * 1e9);

        if (pub_ns - t_sides > 2'000'000'000ull) {
            t_sides = pub_ns;
            write_sides();
        }
        if (profile_on && have_prof && (pub_ns - t_profile) / 1e9 >= 60.0) {
            t_profile = pub_ns;
            fht::bridge::UmeHandProfile cur{prof_scale, prof_digits, prof_settled, true};
            fht::bridge::save_profile(profile_path, cur);
        }
        if (status > 0.0 && (pub_ns - t_status) / 1e9 >= status) {
            const double dt = (pub_ns - t_status) / 1e9;
            const double cpu1 = cpu_seconds();
            std::sort(lat_ms.begin(), lat_ms.end());
            const double med_lat = lat_ms.empty() ? 0.0 : lat_ms[lat_ms.size() / 2];
            const std::string vr_tag = vr_games.status_tag();
            std::printf("%5.1fs %4.1f sets/s  step %4.1f ms  latency %4.1f ms  L %2.0f%% R %2.0f%%  skipped %d  room:%s%s%s  %s  CPU %3.0f%%\n",
                        (pub_ns - start_ns) / 1e9, sets_done / dt, sets_done ? step_ms_sum / sets_done : 0.0, med_lat,
                        sets_done ? 100.0 * left_sets / sets_done : 0.0, sets_done ? 100.0 * right_sets / sets_done : 0.0,
                        passed_by, head_poller.connected() ? "on" : "off", vr_tag.empty() ? "" : "  ", vr_tag.c_str(),
                        ume_handle->status_summary().c_str(), 100.0 * (cpu1 - cpu0) / dt);
            std::fflush(stdout);
            t_status = pub_ns;
            cpu0 = cpu1;
            sets_done = passed_by = left_sets = right_sets = 0;
            step_ms_sum = 0.0;
            lat_ms.clear();
        }
    }

    // Persist profile and cleanly release published state on shutdown.
    if (profile_on) {
        float sc = 1.0f;
        std::array<float, 5> dg{1, 1, 1, 1, 1};
        bool settled = false;
        if (ume_handle->read_profile(sc, dg, settled))
            fht::bridge::save_profile(profile_path, {sc, dg, settled, true});
    }
    if (parked) unlink(hands_want_file.c_str());
    if (publish) {
        unlink(sides_file.c_str());
        const uint64_t end_ns = mono_ns();
        pub.write({}, end_ns, end_ns, {}, false);
        if (gestures_on) {
            gestures.release(static_cast<int64_t>(end_ns));
            gpub.write(gestures, end_ns, end_ns);
        }
    }

    // Auto-re-exec on ft-camd restart (same contract as hands/track/main.cpp).
    if (exit_code == 2 && publish && !g_stop) {
        CamRing next;
        ino_t next_ino = ring_st.st_ino;
        for (const uint64_t t = mono_ns(); !g_stop && mono_ns() - t < 15'000'000'000ull;
             std::this_thread::sleep_for(std::chrono::milliseconds(100))) {
            struct stat st{};
            std::string e;
            if (next_ino == ring_st.st_ino && stat(ring_path.c_str(), &st) == 0 && st.st_ino != ring_st.st_ino &&
                next.open(ring_path.c_str(), e))
                next_ino = st.st_ino;
            if (next_ino != ring_st.st_ino && next.alive()) {
                std::printf("ft-hands-ume: ft-camd is back: restarting on its cameras\n");
                std::fflush(stdout);
                execv("/proc/self/exe", argv);
                std::perror("execv /proc/self/exe");
                break;
            }
        }
    }
    return exit_code;
}
