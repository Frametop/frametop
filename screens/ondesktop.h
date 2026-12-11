// The games running on the Frametop desktop: steam/ft-ondesktop leaves a file named for its process,
// which becomes the game's, in <runtime folder>/frametop-ondesktop.
// Tested by screens/tests/ondesktop-test.cpp.
#pragma once

#include <signal.h>
#include <sys/types.h>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace ondesktop {

// One of them still runs. A file whose process has ended goes.
inline bool Running(const std::string &dir) {
    namespace fs = std::filesystem;
    bool any = false;
    std::error_code none;
    for (fs::directory_iterator it(dir, none), end; !none && it != end; it.increment(none)) {
        const long pid = std::strtol(it->path().filename().c_str(), nullptr, 10);
        if (pid > 0 && !kill(pid_t(pid), 0)) any = true;
        else {
            std::error_code gone;
            fs::remove(it->path(), gone);
        }
    }
    return any;
}

inline bool Running() {
    const char *run = std::getenv("XDG_RUNTIME_DIR");
    return run && *run && Running(std::string(run) + "/frametop-ondesktop");
}

}  // namespace ondesktop
