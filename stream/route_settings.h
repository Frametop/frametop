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
// kRerouteHoldMaxSeconds. A direct stream that lasted longer than that clears it.
constexpr int kRerouteSettledSeconds = 600, kRerouteHoldFirstSeconds = 60, kRerouteHoldMaxSeconds = 600;

struct RerouteHistory {
    int64_t moved_ns = 0;  // the last move to a direct address (CLOCK_MONOTONIC); 0: none
    int hold_s = 0;        // how long the stream that moved had waited before it watched
};

// The seconds a stream starting through the host's own address at now_ns waits before it watches.
inline int RerouteHold(const RerouteHistory &h, int64_t now_ns) {
    const int64_t since = now_ns - h.moved_ns;
    if (h.moved_ns <= 0 || since < 0 || since > kRerouteSettledSeconds * 1'000'000'000LL) return 0;
    return std::min(kRerouteHoldMaxSeconds, std::max(kRerouteHoldFirstSeconds, 2 * std::max(0, h.hold_s)));
}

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
    long long moved = 0;
    int hold = 0;
    if (std::fscanf(f, "%lld %d", &moved, &hold) == 2 && moved > 0 && hold >= 0) h = {moved, hold};
    std::fclose(f);
    return h;
}

inline void WriteRerouteHistory(const std::string &path, const RerouteHistory &h) {
    std::FILE *f = path.empty() ? nullptr : std::fopen(path.c_str(), "we");
    if (!f) return;
    std::fprintf(f, "%lld %d\n", static_cast<long long>(h.moved_ns), h.hold_s);
    std::fclose(f);
}

// Applies the route's settings to *width, *height, *fps and *bitrate. True if the display has
// settings for it. A size takes both numbers, even ones (an encoder sends nothing for an odd one).
// The network uses the dongle's settings unless it has its own (user, 2026-11-29): the display's
// own, then what a direct route still has of its own from before the display's were the dongle's
// (Remote Displays saves those as the display's), then the network's.
inline bool RouteSettings(const nlohmann::json &layout, const std::string &host, const std::string &id,
                          const std::string &via, int *width, int *height, int *fps, int *bitrate) {
    if (!layout.is_object() || !layout.contains("hosts") || !layout["hosts"].is_array()) return false;
    for (const auto &h : layout["hosts"]) {
        if (!h.is_object() || h.value("address", "") != host || !h.contains("displays") || !h["displays"].is_array())
            continue;
        for (const auto &d : h["displays"]) {
            if (!d.is_object() || d.value("client", "") != id) continue;
            if (!d.contains("routes") || !d["routes"].is_object()) return false;
            const nlohmann::json &routes = d["routes"];
            const auto apply = [&](const std::string &name) {
                if (!routes.contains(name) || !routes[name].is_object()) return false;
                const nlohmann::json &r = routes[name];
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
            };
            const bool dongles = via == "network" && apply("direct");
            return apply(via) || dongles;
        }
    }
    return false;
}
