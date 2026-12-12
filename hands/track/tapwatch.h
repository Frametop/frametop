// The index and middle pinches' press and release distances from frametop.conf's HANDS_TAP_INDEX_* and
// HANDS_TAP_MIDDLE_* (conf/fttaps.h), followed live: the file is looked at once a second, and read
// again when its time or size changes, so a Frametop Settings slider takes effect without restarting
// hand tracking. A finger with no setting keeps the distances ft-hands started with (pinch.h's,
// --pinch-begin and --pinch-end, HANDS_PINCH_END).
#pragma once

#include "../../conf/fttaps.h"

#include <sys/stat.h>

#include <cstdint>
#include <string>

class TapWatch {
public:
    TapWatch(ft_taps::Distances index_def, ft_taps::Distances middle_def, std::string path = ft_conf::Path())
        : path_(std::move(path)) {
        def_[0] = index_def, def_[1] = middle_def;
        now_[0] = index_def, now_[1] = middle_def;
    }

    // now_ns: any monotonic clock. True when either finger's distances changed since the last call
    // that returned true (the first look counts as a change, so the caller applies them).
    bool check(uint64_t now_ns) {
        if (looked_ && now_ns - at_ < 1'000'000'000) return false;
        at_ = now_ns;
        struct stat st;
        const bool there = stat(path_.c_str(), &st) == 0;
        const int64_t mtime = there ? int64_t(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec : 0;
        const int64_t size = there ? int64_t(st.st_size) : -1;
        if (looked_ && mtime == mtime_ && size == size_) return false;
        const bool first = !looked_;
        looked_ = true, mtime_ = mtime, size_ = size;
        const auto conf = ft_conf::Read(path_);
        bool changed = first;
        for (int f = 0; f < 2; ++f) {
            const ft_taps::Distances d = ft_taps::Read(conf, f, def_[f]);
            changed = changed || d != now_[f];
            now_[f] = d;
        }
        return changed;
    }
    const ft_taps::Distances &index() const { return now_[0]; }
    const ft_taps::Distances &middle() const { return now_[1]; }

private:
    std::string path_;
    ft_taps::Distances def_[2], now_[2];
    bool looked_ = false;
    uint64_t at_ = 0;
    int64_t mtime_ = 0, size_ = -1;
};
