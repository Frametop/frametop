// The ways to a host and a remote display's stream settings for each (Route, WatchDirect and main
// in ft-stream.cpp and ft-appless.cpp). A host's entry in ~/.config/frametop-layout.json has its
// "route" (auto, network or dongle) and its "direct" addresses; a display's entry can give a size,
// fps and bitrate per route:
//   "routes": {"direct": {"fps": 60, "bitrate": 15000}, "network": {"size": [1920, 1080], "bitrate": 4000}}
// "direct" is a stream through one of the host's direct addresses (its dongle, or a second link
// such as its Ethernet), "network" one through its own address. What a route leaves out stays as
// ft-screens passed it, and bitrate 0 is the default for the size and fps (main). A value out of
// range is ignored. ft-layout's "remote set ID direct.bitrate=KBPS network.size=WxH" writes them.
// A route's size is the stream's in pixels (user, 2026-11-29: "so you can also have a different
// resolution per stream type"): the host scales its monitor's picture to it, or makes a virtual
// display that size, and the panel stays as wide as it was.
#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

constexpr int kRouteFpsMax = 240, kRouteBitrateMax = 500000;  // kbit/s; ft-layout checks the same
constexpr int kRouteSizeMin = 64, kRouteSizeMax = 8192;        // pixels a side, as main takes for --size

// A host's route (auto when it has none) and its direct addresses; known is false without an entry.
struct HostRoute {
    bool known = false;
    std::string mode = "auto";
    std::vector<std::string> direct;
};

inline HostRoute HostRouteOf(const nlohmann::json &layout, const std::string &host) {
    HostRoute out;
    if (!layout.is_object() || !layout.contains("hosts") || !layout["hosts"].is_array()) return out;
    for (const auto &h : layout["hosts"]) {
        if (!h.is_object() || h.value("address", "") != host) continue;
        out.known = true;
        if (h.contains("route") && h["route"].is_string()) out.mode = h["route"].get<std::string>();
        if (h.contains("direct") && h["direct"].is_array())
            for (const auto &d : h["direct"])
                if (d.is_string()) out.direct.push_back(d.get<std::string>());
        break;
    }
    return out;
}

// While a stream goes through the host's own address with route auto, a direct address that
// starts answering takes it over (WatchDirect): once it has answered this many checks in a row,
// kRerouteCheckSeconds apart, so a link that's still coming up isn't taken.
constexpr int kRerouteAnswers = 2, kRerouteCheckSeconds = 10;

struct RerouteWatch {
    int streak = 0;
    // One check, whether a direct address answered: true when it's time to move.
    bool Check(bool answered) {
        streak = answered ? streak + 1 : 0;
        return streak >= kRerouteAnswers;
    }
};

// Whether a stream through the host's own address watches at all: only with route auto and a
// direct address to watch. ft-layout starts a host's streams again when its route or its direct
// addresses change, so what the layout says as the stream starts holds for its whole run.
inline bool WatchesDirect(const HostRoute &h) { return h.known && h.mode == "auto" && !h.direct.empty(); }

// A direct link that answers but can't hold a stream (a dongle at the edge of its range) would
// take the stream again half a minute after each loss, for good: ft-screens' own back-off never
// counts it, as every run lasts longer than its 20 s. So the moves are remembered across a
// host's ft-streams (RerouteHistory, a file in $XDG_RUNTIME_DIR), and a stream that starts
// through the host's own address within kRerouteSettledSeconds of the last move waits before it
// watches: kRerouteHoldFirstSeconds, then twice the last wait each time, up to
// kRerouteHoldMaxSeconds. A direct stream that lasted longer than that clears it. A stream that
// left a direct address (DirectWatch, below) counts as a move, so its wait runs from there.
constexpr int kRerouteSettledSeconds = 600, kRerouteHoldFirstSeconds = 60, kRerouteHoldMaxSeconds = 600;

struct RerouteHistory {
    int64_t moved_ns = 0;  // the last move to a direct address (CLOCK_MONOTONIC); 0: none
    int hold_s = 0;        // how long the stream that moved had waited before it watched
    int64_t left_ns = 0;   // a stream left a direct address then, and none has moved back since; 0: no
};

// The seconds a stream starting through the host's own address at now_ns waits before it watches.
inline int RerouteHold(const RerouteHistory &h, int64_t now_ns) {
    const int64_t since = now_ns - h.moved_ns;
    if (h.moved_ns <= 0 || since < 0 || since > kRerouteSettledSeconds * 1'000'000'000LL) return 0;
    return std::min(kRerouteHoldMaxSeconds, std::max(kRerouteHoldFirstSeconds, 2 * std::max(0, h.hold_s)));
}

// The history once a stream that started at started_ns left its direct address. A link that had
// held longer than kRerouteSettledSeconds starts over at the shortest wait. A host's other
// streams leave too, seconds apart: they find the same wait, not a longer one each.
inline RerouteHistory AfterLeaving(RerouteHistory h, int64_t started_ns, int64_t now_ns) {
    constexpr int64_t kSettled = kRerouteSettledSeconds * 1'000'000'000LL;
    if (now_ns - started_ns > kSettled || h.moved_ns <= 0 || started_ns - h.moved_ns > kSettled) h.hold_s = 0;
    h.moved_ns = h.left_ns = now_ns;
    return h;
}

// Whether a stream starting now keeps off the direct addresses, though one may answer: a stream
// left one a moment ago, and the wait for it (RerouteHold) isn't over.
inline bool KeepsOffDirect(const RerouteHistory &h, int64_t now_ns) {
    return h.left_ns > 0 && h.left_ns == h.moved_ns && now_ns >= h.left_ns &&
           now_ns - h.left_ns < RerouteHold(h, now_ns) * 1'000'000'000LL;
}

// While a stream goes through a direct address with route auto, whether to leave it for the
// host's own address: a dongle carried out of range froze the panel, and the PC's cursor in its
// picture, for the 10 s moonlight takes to give the connection up. A host sends a picture only
// when its screen changes, so no picture says nothing. Two things do, and only with the host's
// own address answering (a host that's asleep or restarting has nowhere better to be reached):
//   - Gone: nothing at all has come for kDirectQuietMs (no picture, no sound), and the address
//     then misses kDirectMisses checks in a row, kDirectCheckMs apart. About 2.5 s in all.
//   - Poor: moonlight has called the connection poor (CONN_STATUS_POOR: a third of a few
//     seconds' pictures lost, or 15% twice running) for kDirectPoorMs without a break.
constexpr int kDirectQuietMs = 1000, kDirectMisses = 3, kDirectCheckMs = 500, kDirectAnswerMs = 400;
constexpr int kDirectPoorMs = 5000;
constexpr int kDirectAgainMs = 2000;  // the next check after an answer, or with nowhere to go

// Since when the connection is poor, by moonlight's word and the pictures. It looks again only as
// pictures come, so its "poor" outlives a burst of loss on a desktop that then stands still: it
// counts only while they come, and from the start again after a pause.
constexpr int kPoorPauseMs = 3000;
struct PoorLink {
    int64_t since_ns = 0, picture_ns = 0;
    void Said(bool poor, int64_t now_ns) { since_ns = poor ? now_ns : 0; }
    void Picture(int64_t now_ns) {
        if (since_ns && now_ns - picture_ns > kPoorPauseMs * 1'000'000LL) since_ns = now_ns;
        picture_ns = now_ns;
    }
    int64_t Since(int64_t now_ns) const { return now_ns - picture_ns > kPoorPauseMs * 1'000'000LL ? 0 : since_ns; }
};

struct DirectWatch {
    enum class Leave { No, Gone, Poor };
    int misses = 0;
    int64_t next_ns = 0, seen_ns = 0;

    // Asked many times a second. arrived(): when something last came from the host (0: nothing
    // yet, the connection is still being made). poor_ns: poor since then, 0 when it isn't.
    // direct(), own(): whether that address answers a check now (each may take a while).
    template <class Arrived, class Direct, class Own>
    Leave Check(int64_t now_ns, Arrived &&arrived, int64_t poor_ns, Direct &&direct, Own &&own) {
        constexpr int64_t kMs = 1'000'000;
        const int64_t last = arrived();
        if (last != seen_ns) seen_ns = last, misses = 0;
        if (last <= 0 || now_ns < next_ns) return Leave::No;
        Leave why = Leave::No;
        if (now_ns - last >= kDirectQuietMs * kMs) {
            const bool ok = direct();
            misses = ok ? 0 : misses + 1;
            next_ns = now_ns + (ok ? kDirectAgainMs : kDirectCheckMs) * kMs;
            if (misses >= kDirectMisses) why = Leave::Gone;
        }
        if (why == Leave::No && poor_ns > 0 && now_ns - poor_ns >= kDirectPoorMs * kMs) why = Leave::Poor;
        if (why == Leave::No) return why;
        const bool elsewhere = own();
        if (why == Leave::Gone && arrived() != last) return misses = 0, Leave::No;  // it came back meanwhile
        if (elsewhere) return why;
        misses = 0, next_ns = now_ns + kDirectAgainMs * kMs;
        return Leave::No;
    }
};

// Where a host's history is kept: "" without a runtime folder (then nothing is remembered). It
// goes with the session, as the monotonic clock's times in it do with a reboot.
inline std::string RerouteHistoryPath(const char *runtime_dir, const std::string &host) {
    if (!runtime_dir || !*runtime_dir) return "";
    std::string name = host;
    for (char &c : name)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_')) c = '_';
    return std::string(runtime_dir) + "/frametop-reroute-" + name;
}

inline RerouteHistory ReadRerouteHistory(const std::string &path) {
    RerouteHistory h;
    std::FILE *f = path.empty() ? nullptr : std::fopen(path.c_str(), "re");
    if (!f) return h;
    long long moved = 0, left = 0;
    int hold = 0;
    if (std::fscanf(f, "%lld %d %lld", &moved, &hold, &left) >= 2 && moved > 0 && hold >= 0)
        h = {moved, hold, left > 0 ? left : 0};
    std::fclose(f);
    return h;
}

inline void WriteRerouteHistory(const std::string &path, const RerouteHistory &h) {
    std::FILE *f = path.empty() ? nullptr : std::fopen(path.c_str(), "we");
    if (!f) return;
    std::fprintf(f, "%lld %d %lld\n", static_cast<long long>(h.moved_ns), h.hold_s, static_cast<long long>(h.left_ns));
    std::fclose(f);
}

// Applies the route's settings to *width, *height, *fps and *bitrate. True if the display has
// settings for it. A size takes both numbers, even ones (an encoder sends nothing for an odd one).
inline bool RouteSettings(const nlohmann::json &layout, const std::string &host, const std::string &id,
                          const std::string &via, int *width, int *height, int *fps, int *bitrate) {
    if (!layout.is_object() || !layout.contains("hosts") || !layout["hosts"].is_array()) return false;
    for (const auto &h : layout["hosts"]) {
        if (!h.is_object() || h.value("address", "") != host || !h.contains("displays") || !h["displays"].is_array())
            continue;
        for (const auto &d : h["displays"]) {
            if (!d.is_object() || d.value("client", "") != id) continue;
            if (!d.contains("routes") || !d["routes"].is_object() || !d["routes"].contains(via)) return false;
            const nlohmann::json &r = d["routes"][via];
            if (!r.is_object()) return false;
            const auto take = [&r](const char *key, long long lo, long long hi, int *out) {
                if (!r.contains(key) || !r[key].is_number_integer()) return;
                const long long v = r[key].get<long long>();
                if (v >= lo && v <= hi) *out = int(v);
            };
            take("fps", 1, kRouteFpsMax, fps);
            take("bitrate", 0, kRouteBitrateMax, bitrate);
            if (r.contains("size") && r["size"].is_array() && r["size"].size() == 2 && r["size"][0].is_number_integer() &&
                r["size"][1].is_number_integer()) {
                const long long w = r["size"][0].get<long long>(), hh = r["size"][1].get<long long>();
                if (w >= kRouteSizeMin && w <= kRouteSizeMax && hh >= kRouteSizeMin && hh <= kRouteSizeMax)
                    *width = int(w) & ~1, *height = int(hh) & ~1;
            }
            return true;
        }
    }
    return false;
}
