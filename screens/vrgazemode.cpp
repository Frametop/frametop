// Whether gaze mode is on, for the palm menu's Quick Eye Calibrate row (vrquick.cpp): the pointer
// helper's answer to "gaze ?" ("ok on" or "ok off"), asked about every 2 s from a socket of our own
// (autobound, so the answer has somewhere to go). No answer for 5 s (no helper): off.
#include "vrpanel.h"
#include "../conf/ftsock.h"

#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace ftvr {
namespace {

constexpr int64_t kAskMs = 2000, kStaleMs = 5000;

struct {
    int fd = -1;
    int64_t askedMs = INT64_MIN / 2, heardMs = INT64_MIN / 2;
    bool on = false;
} g_gazeMode;

bool Open() {
    if (g_gazeMode.fd >= 0) return true;
    const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return false;
    sockaddr_un me{};
    me.sun_family = AF_UNIX;
    if (bind(fd, reinterpret_cast<sockaddr *>(&me), sizeof(sa_family_t)) != 0) {   // (autobind)
        close(fd);
        return false;
    }
    g_gazeMode.fd = fd;
    return true;
}

}  // namespace

bool GazeModeOn() {
    const int64_t now = NowMs();
    if (Open()) {
        char buf[64];
        ssize_t n;
        while ((n = recv(g_gazeMode.fd, buf, sizeof buf - 1, MSG_DONTWAIT)) > 0) {
            buf[n] = 0;
            if (std::strncmp(buf, "ok ", 3) == 0) g_gazeMode.on = std::strncmp(buf + 3, "on", 2) == 0, g_gazeMode.heardMs = now;
        }
        if (now - g_gazeMode.askedMs >= kAskMs) {
            g_gazeMode.askedMs = now;
            static const char kAsk[] = "gaze ?";
            ft_sock_send(g_gazeMode.fd, FT_SOCK_POINTER_HELPER, kAsk, sizeof kAsk - 1, MSG_DONTWAIT);
        }
    }
    return g_gazeMode.on && now - g_gazeMode.heardMs < kStaleMs;
}

}  // namespace ftvr
