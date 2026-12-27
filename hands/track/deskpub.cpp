#include "deskpub.h"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

DeskPublisher::~DeskPublisher() {
    if (out_) munmap(out_, sizeof(fh_desk_t));
}

bool DeskPublisher::open(const std::string &dir, std::string &err) {
    const std::string path = dir + "/desk";
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return err = path + ": " + std::strerror(errno), false;
    if (ftruncate(fd, sizeof(fh_desk_t)) < 0) {
        err = path + ": " + std::strerror(errno);
        close(fd);
        return false;
    }
    void *m = mmap(nullptr, sizeof(fh_desk_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return err = path + ": can't map it", false;
    out_ = static_cast<fh_desk_t *>(m);
    return true;
}

void DeskPublisher::fill(const std::vector<QuestHands::Seen> &seen, uint64_t capture_ns, fh_desk_t &out) {
    const QuestHands::Seen *side[2] = {};
    for (const QuestHands::Seen &s : seen) {
        const QuestHands::Seen *&best = side[s.right];
        if (!best || s.confidence > best->confidence) best = &s;
    }
    std::memcpy(out.magic, FH_DESK_MAGIC, sizeof out.magic);
    out.version = FH_DESK_VERSION, out.size = sizeof(fh_desk_t);
    out.capture_ns = capture_ns, out.nhands = 0;
    std::memset(out.hands, 0, sizeof out.hands);
    for (const QuestHands::Seen *s : side) {
        if (!s) continue;
        fh_desk_hand_t &h = out.hands[out.nhands++];
        h.id = uint32_t(s->id), h.flags = s->right ? FH_DESK_RIGHT : 0, h.confidence = s->confidence;
        for (size_t i = 0; i < FH_DESK_POINTS; ++i)
            for (size_t j = 0; j < 3; ++j) h.pts[i][j] = float(s->pts[i][j]);
        std::copy_n(s->features.begin(), std::min<size_t>(s->features.size(), FH_DESK_FEATURES), h.features);
    }
}

void DeskPublisher::write(const std::vector<QuestHands::Seen> &seen, uint64_t capture_ns) {
    if (!out_) return;
    seq_ = std::max(seq_, out_->seq / 2);
    __atomic_store_n(&out_->seq, 2 * ++seq_ - 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    fill(seen, capture_ns, *out_);
    __atomic_store_n(&out_->seq, 2 * seq_, __ATOMIC_RELEASE);
}
