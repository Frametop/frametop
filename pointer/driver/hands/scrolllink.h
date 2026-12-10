// A hand's three-finger scroll, to ft-screens, which scrolls Frametop's own panels with it as a touch screen
// does (screens/handscroll.h): "handscroll DEVICE ID X Y SPEED" each hand frame while it's held, X right and Y
// up in metres since it began, and "handscroll DEVICE ID end" as it lets go. With no ft-screens they go nowhere.
#pragma once

#include "../../../conf/ftsock.h"

#include <cstdint>
#include <unistd.h>

namespace fthand {

class ScrollLink {
public:
    ~ScrollLink() { if (fd_ >= 0) close(fd_); }
    int Begin() { return ++id_; }
    void Move(uint32_t device, int id, double x, double y, double speed) {
        char msg[96];
        Send(msg, std::snprintf(msg, sizeof msg, "handscroll %u %d %.4f %.4f %.3f", device, id, x, y, speed));
    }
    void End(uint32_t device, int id) {
        char msg[96];
        Send(msg, std::snprintf(msg, sizeof msg, "handscroll %u %d end", device, id));
    }

private:
    void Send(const char *msg, int n) {
        if (fd_ < 0) fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        ft_sock_send(fd_, FT_SOCK_SCREENS, msg, size_t(n), MSG_DONTWAIT);
    }
    int fd_ = -1, id_ = 0;
};

}  // namespace fthand
