// End-to-end ARM64 ONNX Runtime + NPU-socket test for hands/umeframe.
// Run inside the Frametop container with staged UmeTrack models:
//   build/ort-e2e-test /path/to/umetrack_models_dir
#include "../backends/ort_session.h"
#include "../backends/umetrack/crop_encoder.h"

#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace fht;
using namespace fht::umetrack;

// Minimal mock ft-npud-ume.sock server using real SOCK_SEQPACKET + memfd_create + SCM_RIGHTS.
class MockUmeNpuServer {
public:
    MockUmeNpuServer(std::string dir, int c, int hw) : dir_(std::move(dir)), c_(c), hw_(hw) {}
    ~MockUmeNpuServer() { stop(); }

    bool start() {
        sock_path_ = dir_ + "/ft-npud-ume.sock";
        unlink(sock_path_.c_str());
        listen_fd_ = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
        if (listen_fd_ < 0) return false;
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::strncpy(addr.sun_path, sock_path_.c_str(), sizeof(addr.sun_path) - 1);
        if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) return false;
        if (::listen(listen_fd_, 2) < 0) return false;

        const size_t floats_per_crop = static_cast<size_t>(c_) * hw_ * hw_;
        shm_bytes_ = NpuCropEncoder::kOutsOff + NpuCropEncoder::kMaxCrops * floats_per_crop * sizeof(float);
        shm_bytes_ = (shm_bytes_ + 4095) & ~size_t(4095);
        memfd_ = memfd_create("ft-npud-ume-test", MFD_CLOEXEC);
        if (memfd_ < 0 || ftruncate(memfd_, static_cast<off_t>(shm_bytes_)) < 0) return false;
        shm_ = static_cast<uint8_t*>(mmap(nullptr, shm_bytes_, PROT_READ | PROT_WRITE, MAP_SHARED, memfd_, 0));
        if (shm_ == MAP_FAILED) return false;

        uint32_t hdr[4] = {NpuCropEncoder::kMagic, static_cast<uint32_t>(c_), static_cast<uint32_t>(hw_),
                           static_cast<uint32_t>(NpuCropEncoder::kMaxCrops)};
        std::memcpy(shm_, hdr, sizeof(hdr));

        thread_ = std::thread([this] { serve(); });
        return true;
    }

    void stop() {
        stop_.store(true);
        if (listen_fd_ >= 0) {
            shutdown(listen_fd_, SHUT_RDWR);
            ::close(listen_fd_);
            listen_fd_ = -1;
        }
        int cfd = client_fd_.exchange(-1);
        if (cfd >= 0) {
            shutdown(cfd, SHUT_RDWR);
            ::close(cfd);
        }
        if (thread_.joinable()) thread_.join();
        if (shm_ && shm_ != MAP_FAILED) munmap(shm_, shm_bytes_), shm_ = nullptr;
        if (memfd_ >= 0) ::close(memfd_), memfd_ = -1;
        if (!sock_path_.empty()) unlink(sock_path_.c_str());
    }

    int served() const { return served_.load(); }

private:
    void serve() {
        const size_t floats_per_crop = static_cast<size_t>(c_) * hw_ * hw_;
        while (!stop_.load()) {
            int cfd = ::accept4(listen_fd_, nullptr, nullptr, SOCK_CLOEXEC);
            if (cfd < 0) break;
            client_fd_.store(cfd);
            // Send HELLO (0x01) + memfd via SCM_RIGHTS
            uint8_t hello = 0x01;
            iovec iov{&hello, 1};
            alignas(cmsghdr) char cbuf[CMSG_SPACE(sizeof(int))] = {};
            msghdr msg{};
            msg.msg_iov = &iov;
            msg.msg_iovlen = 1;
            msg.msg_control = cbuf;
            msg.msg_controllen = sizeof(cbuf);
            cmsghdr* ch = CMSG_FIRSTHDR(&msg);
            ch->cmsg_level = SOL_SOCKET;
            ch->cmsg_type = SCM_RIGHTS;
            ch->cmsg_len = CMSG_LEN(sizeof(int));
            std::memcpy(CMSG_DATA(ch), &memfd_, sizeof(int));
            if (sendmsg(cfd, &msg, MSG_NOSIGNAL) != 1) {
                int old = client_fd_.exchange(-1);
                if (old >= 0) ::close(old);
                continue;
            }
            uint8_t req = 0;
            while (!stop_.load() && ::recv(cfd, &req, 1, 0) == 1) {
                if (req < 1 || req > NpuCropEncoder::kMaxCrops) break;
                // Deterministic function of each crop's first pixel -> proves round-trip!
                float* out = reinterpret_cast<float*>(shm_ + NpuCropEncoder::kOutsOff);
                for (int i = 0; i < req; ++i) {
                    const uint8_t px0 = shm_[NpuCropEncoder::kCropsOff + static_cast<size_t>(i) * NpuCropEncoder::kCropBytes];
                    const float val = static_cast<float>(px0) / 255.0f + static_cast<float>(i);
                    for (size_t k = 0; k < floats_per_crop; ++k) out[i * floats_per_crop + k] = val;
                }
                __atomic_thread_fence(__ATOMIC_RELEASE);
                uint8_t ok = 0x00;
                if (::send(cfd, &ok, 1, MSG_NOSIGNAL) != 1) break;
                ++served_;
            }
            int old = client_fd_.exchange(-1);
            if (old >= 0) ::close(old);
        }
    }

    std::string dir_, sock_path_;
    int c_ = 72, hw_ = 6;
    int listen_fd_ = -1, memfd_ = -1;
    std::atomic<int> client_fd_{-1};
    uint8_t* shm_ = nullptr;
    size_t shm_bytes_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<int> served_{0};
    std::thread thread_;
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <umetrack_models_dir>\n", argv[0]);
        return 2;
    }
    const std::string dir = argv[1];
    std::string err;

    // 1. Verify FP32 split encoder + 2-view head matches monolithic umetrack_2view.onnx!
    auto enc_fp = std::make_shared<OrtCropEncoder>();
    assert(enc_fp->load(dir + "/umetrack_enc.onnx", 1, err));
    assert(enc_fp->feat_channels() == 72 && enc_fp->feat_hw() == 6);

    OrtSession head2, mono2, shead;
    assert(head2.load(dir + "/umetrack_head_2view.onnx", 1, err));
    assert(mono2.load(dir + "/umetrack_2view.onnx", 1, err));
    assert(shead.load(dir + "/umetrack_head_scale.onnx", 1, err));

    const int B = 1, V = 2;
    std::vector<float> crop_data(B * V * 96 * 96);
    for (size_t i = 0; i < crop_data.size(); ++i) crop_data[i] = static_cast<float>((i * 37) % 256) / 255.0f;

    auto eye4 = [] { return std::vector<float>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; };
    Tensor images{"images", {B, V, 96, 96}, crop_data};
    Tensor xf_view{"xf_view", {B, V, 4, 4}, {}};
    for (int v = 0; v < V; ++v) {
        auto e = eye4();
        xf_view.data.insert(xf_view.data.end(), e.begin(), e.end());
    }
    Tensor xf_canon{"xf_canon", {B, 4, 4}, eye4()};
    Tensor mem_in{"mem_in", {B, 18, 6, 6}, std::vector<float>(B * 18 * 6 * 6, 0.0f)};
    Tensor xf_mem{"xf_mem", {B, 4, 4}, eye4()};
    Tensor skel_axes{"skel_axes", {B, 22, 3}, std::vector<float>(B * 22 * 3, 0.1f)};
    Tensor skel_rest{"skel_rest", {B, 22, 3}, std::vector<float>(B * 22 * 3, 0.02f)};

    // Monolithic forward
    Tensor m_ja{"joint_angles", {}, {}}, m_wp{"wrist_pts", {}, {}}, m_sg{"sigmas", {}, {}}, m_mo{"mem_out", {}, {}};
    std::vector<Tensor*> m_ins = {&images, &xf_view, &xf_canon, &mem_in, &xf_mem, &skel_axes, &skel_rest};
    std::vector<Tensor*> m_outs = {&m_ja, &m_wp, &m_sg, &m_mo};
    assert(mono2.run(m_ins, m_outs, err));

    // Split forward (OrtCropEncoder + head2 + scale head reusing feats!)
    std::vector<float> feats_buf;
    assert(enc_fp->encode(crop_data.data(), B * V, feats_buf, err));
    Tensor feats{"feats", {B * V, 72, 6, 6}, feats_buf};
    Tensor s_ja{"joint_angles", {}, {}}, s_wp{"wrist_pts", {}, {}}, s_sg{"sigmas", {}, {}}, s_mo{"mem_out", {}, {}};
    std::vector<Tensor*> s_ins = {&feats, &xf_view, &xf_canon, &mem_in, &xf_mem, &skel_axes, &skel_rest};
    std::vector<Tensor*> s_outs = {&s_ja, &s_wp, &s_sg, &s_mo};
    assert(head2.run(s_ins, s_outs, err));

    float max_ja = 0.0f, max_wp = 0.0f;
    for (size_t i = 0; i < m_ja.data.size(); ++i) max_ja = std::max(max_ja, std::fabs(m_ja.data[i] - s_ja.data[i]));
    for (size_t i = 0; i < m_wp.data.size(); ++i) max_wp = std::max(max_wp, std::fabs(m_wp.data[i] - s_wp.data[i]));
    std::printf("C++ ARM64 split vs monolithic FP32: max_ja=%.2e max_wp=%.2e\n", max_ja, max_wp);
    assert(max_ja < 1e-4f && max_wp < 1e-4f);

    // Split scale head reusing feats
    Tensor scale_out{"scale", {}, {}};
    std::vector<Tensor*> sc_ins = {&feats, &xf_view, &xf_canon, &mem_in, &xf_mem};
    std::vector<Tensor*> sc_outs = {&scale_out};
    assert(shead.run(sc_ins, sc_outs, err));
    assert(scale_out.data.size() == 1 && scale_out.data[0] > 0.5f && scale_out.data[0] < 2.0f);

    // 2. Verify INT8 split encoder runs cleanly in ARM64 container!
    auto enc_q = std::make_shared<OrtCropEncoder>();
    assert(enc_q->load(dir + "/umetrack_enc_int8.onnx", 2, err));
    std::vector<float> feats_q;
    assert(enc_q->encode(crop_data.data(), 2, feats_q, err));
    assert(feats_q.size() == 2 * 72 * 6 * 6);

    // 3. Verify NpuCropEncoder real Unix SOCK_SEQPACKET + memfd round-trip AND CPU fallback!
    namespace fs = std::filesystem;
    const fs::path sock_dir = fs::temp_directory_path() / ("ft-ume-npu-" + std::to_string(getpid()));
    fs::create_directories(sock_dir);
    MockUmeNpuServer srv(sock_dir.string(), 72, 6);
    assert(srv.start());

    NpuCropEncoder npu(sock_dir.string(), enc_q);
    std::vector<float> four_crops(4 * 96 * 96, 0.0f);
    four_crops[0 * 96 * 96] = 51.0f / 255.0f;
    four_crops[1 * 96 * 96] = 102.0f / 255.0f;
    four_crops[2 * 96 * 96] = 153.0f / 255.0f;
    four_crops[3 * 96 * 96] = 204.0f / 255.0f;
    std::vector<float> npu_out;
    assert(npu.encode(four_crops.data(), 4, npu_out, err));
    assert(npu.connected() && npu.npu_calls() == 1 && npu.cpu_fallbacks() == 0);
    assert(std::fabs(npu_out[0] - 51.0f / 255.0f) < 1e-5f);
    assert(std::fabs(npu_out[3 * 72 * 6 * 6] - (204.0f / 255.0f + 3.0f)) < 1e-5f);

    // Kill the mock NPU server -> next call must seamlessly fall back to CPU OrtCropEncoder!
    srv.stop();
    std::vector<float> fb_out;
    assert(npu.encode(crop_data.data(), 2, fb_out, err));
    assert(!npu.connected() && npu.cpu_fallbacks() == 1);
    assert(fb_out.size() == feats_q.size());
    fs::remove_all(sock_dir);

    std::printf("ort_e2e_test: ALL PASSED (scale=%.3f, npu_served=%d, fallback_ok)\n", scale_out.data[0], srv.served());
    return 0;
}
