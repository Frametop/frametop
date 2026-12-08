#include "backends/umetrack/crop_encoder.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fht::umetrack {

// ---------------------------------------------------------------- OrtCropEncoder

bool OrtCropEncoder::load(const std::string& path, int threads, std::string& error) {
    if (!sess_.load(path, threads, error)) return false;
    // Probe output shape with a 1-crop zero tensor to discover exact (C, H, W).
    Tensor in{"crops", {1, 1, 96, 96}, std::vector<float>(96 * 96, 0.0f)};
    Tensor out{"feats", {}, {}};
    std::vector<Tensor*> ins = {&in}, outs = {&out};
    if (!sess_.run(ins, outs, error)) return false;
    if (out.shape.size() != 4 || out.shape[1] <= 0 || out.shape[2] <= 0 || out.shape[2] != out.shape[3]) {
        error = path + ": unexpected encoder output shape";
        return false;
    }
    channels_ = static_cast<int>(out.shape[1]);
    hw_ = static_cast<int>(out.shape[2]);
    name_ = path.find("_int8") != std::string::npos ? "ort-cpu-int8" : "ort-cpu-fp32";
    return true;
}

bool OrtCropEncoder::encode(const float* crops, int n_crops, std::vector<float>& out_feats, std::string& error) {
    if (n_crops <= 0) {
        out_feats.clear();
        return true;
    }
    Tensor in{"crops", {static_cast<int64_t>(n_crops), 1, 96, 96}, {}};
    in.data.assign(crops, crops + static_cast<size_t>(n_crops) * 96 * 96);
    Tensor out{"feats", {}, {}};
    std::vector<Tensor*> ins = {&in}, outs = {&out};
    if (!sess_.run(ins, outs, error)) return false;
    const size_t want = static_cast<size_t>(n_crops) * static_cast<size_t>(channels_) * static_cast<size_t>(hw_) * static_cast<size_t>(hw_);
    if (out.data.size() < want) {
        error = "encoder output smaller than expected";
        return false;
    }
    out_feats = std::move(out.data);
    return true;
}

// ---------------------------------------------------------------- NpuCropEncoder

namespace {

constexpr uint8_t kHello = 0x01;
constexpr uint8_t kBusy = 0x02;
constexpr uint8_t kReplyOk = 0x00;
constexpr int kHelloMs = 200;
constexpr int kDefaultRunMs = 150;

int run_timeout_ms() {
    const char* env = std::getenv("FT_UME_NPU_TIMEOUT_MS");
    if (!env || !*env) return kDefaultRunMs;
    const int v = std::atoi(env);
    return std::clamp(v, 20, 30000);
}

std::string resolve_npu_dir(const std::string& dir) {
    const std::string sock = dir + "/ft-npud-ume.sock";
    if (access(sock.c_str(), F_OK) == 0) return dir;
    const std::string host = "/run/host" + dir;
    if (access((host + "/ft-npud-ume.sock").c_str(), F_OK) == 0) return host;
    return dir;
}

bool recv_hello(int fd, uint8_t& tag, int& memfd, std::string& err) {
    pollfd pfd{fd, POLLIN, 0};
    if (poll(&pfd, 1, kHelloMs) <= 0) {
        err = "timeout waiting for HELLO";
        return false;
    }
    uint8_t byte = 0;
    iovec iov{&byte, 1};
    alignas(cmsghdr) char cbuf[CMSG_SPACE(sizeof(int))];
    msghdr msg{};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cbuf;
    msg.msg_controllen = sizeof(cbuf);
    const ssize_t n = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC);
    if (n != 1) {
        err = n < 0 ? std::strerror(errno) : "closed before HELLO";
        return false;
    }
    tag = byte;
    memfd = -1;
    for (cmsghdr* c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS && c->cmsg_len >= CMSG_LEN(sizeof(int))) {
            std::memcpy(&memfd, CMSG_DATA(c), sizeof(int));
            break;
        }
    }
    return true;
}

}  // namespace

NpuCropEncoder::NpuCropEncoder(std::string dir, std::shared_ptr<CropEncoder> fallback,
                               std::string stage4_path, int stage4_threads)
    : dir_(std::move(dir)), fallback_(std::move(fallback)) {
    if (!stage4_path.empty() && access(stage4_path.c_str(), R_OK) == 0) {
        std::string err;
        if (stage4_.load(stage4_path, std::max(1, stage4_threads), err)) {
            stage4_loaded_ = true;
            stage4_label_ = stage4_path.find("_int8") != std::string::npos ? "s4-int8" : "s4-fp32";
        } else {
            last_err_ = "stage4 load failed: " + err;
        }
    }
}

NpuCropEncoder::~NpuCropEncoder() { close_conn(); }

void NpuCropEncoder::release() { close_conn(); }

void NpuCropEncoder::close_conn() {
    if (shm_) {
        munmap(shm_, shm_bytes_);
        shm_ = nullptr;
        shm_bytes_ = 0;
    }
    if (sock_ >= 0) {
        ::close(sock_);
        sock_ = -1;
    }
    stage4_needed_ = false;
}

bool NpuCropEncoder::try_connect() {
    if (sock_ >= 0) return true;
    const auto now = std::chrono::steady_clock::now();
    if (last_try_.time_since_epoch().count() != 0 &&
        std::chrono::duration<double>(now - last_try_).count() < 2.0) {
        return false;
    }
    last_try_ = now;
    if (dir_.empty()) return false;

    const std::string resolved = resolve_npu_dir(dir_);
    const std::string sock_path = resolved + "/ft-npud-ume.sock";
    if (access(sock_path.c_str(), F_OK) != 0) {
        last_err_ = sock_path + " absent";
        return false;
    }

    int fd = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        last_err_ = std::strerror(errno);
        return false;
    }
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (sock_path.size() >= sizeof(addr.sun_path)) {
        ::close(fd);
        last_err_ = "socket path too long";
        return false;
    }
    std::strncpy(addr.sun_path, sock_path.c_str(), sizeof(addr.sun_path) - 1);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        last_err_ = std::strerror(errno);
        ::close(fd);
        return false;
    }

    uint8_t tag = 0;
    int memfd = -1;
    if (!recv_hello(fd, tag, memfd, last_err_)) {
        ::close(fd);
        return false;
    }
    if (tag == kBusy) {
        if (memfd >= 0) ::close(memfd);
        ::close(fd);
        last_err_ = "daemon busy";
        return false;
    }
    if (tag != kHello || memfd < 0) {
        if (memfd >= 0) ::close(memfd);
        ::close(fd);
        last_err_ = "bad HELLO";
        return false;
    }

    struct stat st{};
    if (fstat(memfd, &st) < 0 || static_cast<size_t>(st.st_size) < kOutsOff) {
        ::close(memfd);
        ::close(fd);
        last_err_ = "bad memfd size";
        return false;
    }
    void* map = mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ | PROT_WRITE, MAP_SHARED, memfd, 0);
    ::close(memfd);
    if (map == MAP_FAILED) {
        ::close(fd);
        last_err_ = "mmap failed";
        return false;
    }

    // Validate header: [0]=magic "UME1", [1]=channels, [2]=hw, [3]=max_crops.
    // Accepts either final features (72x6x6) or Stage-3 features (128x12x12) when stage4_ is loaded.
    uint32_t hdr[4] = {};
    std::memcpy(hdr, map, sizeof(hdr));
    const uint32_t want_c = static_cast<uint32_t>(fallback_->feat_channels());
    const uint32_t want_hw = static_cast<uint32_t>(fallback_->feat_hw());
    const bool is_full = (hdr[1] == want_c && hdr[2] == want_hw);
    const bool is_stage3 = (stage4_loaded_ && hdr[1] == kStage3C && hdr[2] == kStage3Hw);
    const size_t floats_per_crop = static_cast<size_t>(hdr[1]) * hdr[2] * hdr[2];
    const size_t need_bytes = kOutsOff + static_cast<size_t>(kMaxCrops) * floats_per_crop * sizeof(float);
    if (hdr[0] != kMagic || (!is_full && !is_stage3) || hdr[3] < kMaxCrops ||
        static_cast<size_t>(st.st_size) < need_bytes) {
        munmap(map, static_cast<size_t>(st.st_size));
        ::close(fd);
        last_err_ = "header mismatch (got " + std::to_string(hdr[1]) + "x" + std::to_string(hdr[2]) +
                    ", stage4_loaded=" + (stage4_loaded_ ? "1" : "0") + ")";
        return false;
    }

    sock_ = fd;
    shm_ = static_cast<uint8_t*>(map);
    shm_bytes_ = static_cast<size_t>(st.st_size);
    out_floats_per_crop_ = floats_per_crop;
    stage4_needed_ = is_stage3;
    last_err_.clear();
    return true;
}

bool NpuCropEncoder::encode(const float* crops, int n_crops, std::vector<float>& out_feats, std::string& error) {
    if (n_crops <= 0) {
        out_feats.clear();
        return true;
    }
    if (n_crops <= kMaxCrops && try_connect()) {
        // Pack float [0..1] crops into u8 [0..255] shared-memory crop slots.
        for (int i = 0; i < n_crops; ++i) {
            const float* src = crops + static_cast<size_t>(i) * kCropBytes;
            uint8_t* dst = shm_ + kCropsOff + static_cast<size_t>(i) * kCropBytes;
            for (size_t p = 0; p < kCropBytes; ++p) {
                int v = static_cast<int>(std::lround(src[p] * 255.0f));
                dst[p] = static_cast<uint8_t>(std::clamp(v, 0, 255));
            }
        }
        __atomic_thread_fence(__ATOMIC_RELEASE);
        const uint8_t req = static_cast<uint8_t>(n_crops);
        const auto t0 = std::chrono::steady_clock::now();
        bool ok = ::send(sock_, &req, 1, MSG_NOSIGNAL) == 1;
        if (ok) {
            pollfd pfd{sock_, POLLIN, 0};
            uint8_t reply = 0xff;
            ok = poll(&pfd, 1, run_timeout_ms()) > 0 && ::recv(sock_, &reply, 1, 0) == 1 && reply == kReplyOk;
        }
        if (ok) {
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            const auto t1 = std::chrono::steady_clock::now();
            const size_t total = static_cast<size_t>(n_crops) * out_floats_per_crop_;
            if (!stage4_needed_) {
                out_feats.resize(total);
                std::memcpy(out_feats.data(), shm_ + kOutsOff, total * sizeof(float));
                npu_ms_sum_ += std::chrono::duration<double, std::milli>(t1 - t0).count();
                ++npu_calls_;
                return true;
            }
            // Stage-3 mode: NPU returned [N, 128, 12, 12]; finish Stage 4 + 1x1 projection in C++ ORT.
            Tensor s3_in{"s3", {static_cast<int64_t>(n_crops), kStage3C, kStage3Hw, kStage3Hw}, {}};
            s3_in.data.resize(total);
            std::memcpy(s3_in.data.data(), shm_ + kOutsOff, total * sizeof(float));
            Tensor s4_out{"feats", {}, {}};
            std::vector<Tensor*> ins = {&s3_in}, outs = {&s4_out};
            std::string s4_err;
            if (stage4_.run(ins, outs, s4_err)) {
                const auto t2 = std::chrono::steady_clock::now();
                out_feats = std::move(s4_out.data);
                npu_ms_sum_ += std::chrono::duration<double, std::milli>(t1 - t0).count();
                stage4_ms_sum_ += std::chrono::duration<double, std::milli>(t2 - t1).count();
                ++npu_calls_;
                return true;
            }
            last_err_ = "stage4 failed: " + s4_err;
        } else {
            last_err_ = "request failed or timed out";
        }
        close_conn();
    }
    ++cpu_fallbacks_;
    return fallback_->encode(crops, n_crops, out_feats, error);
}

std::string NpuCropEncoder::status_summary() const {
    char buf[192];
    if (connected() && stage4_needed_) {
        std::snprintf(buf, sizeof(buf), "npu-ume-%s connected (npu %.2f + s4 %.2f ms avg, %d calls, cpu %d fallbacks)",
                      stage4_label_.c_str(), npu_calls_ ? npu_ms_sum_ / npu_calls_ : 0.0,
                      npu_calls_ ? stage4_ms_sum_ / npu_calls_ : 0.0, npu_calls_, cpu_fallbacks_);
    } else {
        std::snprintf(buf, sizeof(buf), "npu-ume %s (npu %d calls %.2f ms avg, cpu %d fallbacks%s%s)",
                      connected() ? "connected" : "cpu-fallback", npu_calls_,
                      npu_calls_ ? npu_ms_sum_ / npu_calls_ : 0.0, cpu_fallbacks_,
                      last_err_.empty() ? "" : ", last: ", last_err_.c_str());
    }
    return buf;
}

}  // namespace fht::umetrack
