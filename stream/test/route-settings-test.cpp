// A display's settings per route (route_settings.h), offline: no headset, host, or layout file.
#include "../route_settings.h"

#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace {

int g_fail = 0, g_checks = 0;
void Check(bool ok, int line, const char *what) {
    ++g_checks;
    if (!ok) ++g_fail, std::printf("route_settings_test.cpp:%d: FAILED: %s\n", line, what);
}
#define CHECK(cond) Check((cond), __LINE__, #cond)

const nlohmann::json kLayout = nlohmann::json::parse(R"({
  "hosts": [
    {"address": "mac.local", "direct": ["192.168.0.2"], "displays": [
      {"id": "mac-desktop", "client": "frametop-mac-desktop", "fps": 60, "bitrate": 4000,
       "routes": {"direct": {"bitrate": 15000}, "network": {"fps": 30, "bitrate": 4000}}},
      {"id": "mac-plain", "client": "frametop-mac-plain", "fps": 60, "bitrate": 4000},
      {"id": "mac-odd", "client": "frametop-mac-odd",
       "routes": {"direct": {"fps": 0, "bitrate": -5}, "network": {"fps": 241, "bitrate": 500001},
                  "dongle": {"bitrate": 9000}}},
      {"id": "mac-wrong", "client": "frametop-mac-wrong",
       "routes": {"direct": {"fps": "60", "bitrate": 1.5e4}, "network": [1, 2]}},
      {"id": "mac-default", "client": "frametop-mac-default", "routes": {"direct": {"bitrate": 0}}},
      {"id": "mac-sized", "client": "frametop-mac-sized",
       "routes": {"network": {"size": [1921, 1081], "bitrate": 9000}, "direct": {"size": [32, 9000]}}},
      {"id": "mac-missized", "client": "frametop-mac-missized",
       "routes": {"network": {"size": [1920]}, "direct": {"size": "1920x1080"}}},
      {"id": "mac-before", "client": "frametop-mac-before",
       "routes": {"direct": {"size": [1280, 720], "fps": 90, "bitrate": 35000}, "network": {"bitrate": 10000}}}
    ]},
    {"address": "pc.local", "displays": [
      {"id": "pc-desktop", "client": "frametop-mac-desktop", "routes": {"direct": {"bitrate": 50000}}}
    ]}
  ]
})");

struct Got {
    bool routed;
    int fps, bitrate;
    int width = 2560, height = 1440;
};

Got Resolve(const nlohmann::json &layout, const char *host, const char *id, const char *via) {
    Got g{false, 60, 4000};
    g.routed = RouteSettings(layout, host, id, via, &g.width, &g.height, &g.fps, &g.bitrate);
    return g;
}

}  // namespace

int main() {
    // Each route takes its own settings; what it leaves out stays as passed.
    Got g = Resolve(kLayout, "mac.local", "frametop-mac-desktop", "direct");
    CHECK(g.routed), CHECK(g.fps == 60), CHECK(g.bitrate == 15000);
    g = Resolve(kLayout, "mac.local", "frametop-mac-desktop", "network");
    CHECK(g.routed), CHECK(g.fps == 30), CHECK(g.bitrate == 4000);

    // No settings for the route: unchanged, and not routed.
    g = Resolve(kLayout, "mac.local", "frametop-mac-plain", "direct");
    CHECK(!g.routed), CHECK(g.fps == 60), CHECK(g.bitrate == 4000);

    // The same client id under another host is that host's display, not this one.
    g = Resolve(kLayout, "pc.local", "frametop-mac-desktop", "direct");
    CHECK(g.routed), CHECK(g.bitrate == 50000), CHECK(g.fps == 60);

    // The network uses the dongle's settings unless it has its own: what a direct route still has of
    // its own (from before the display's own were the dongle's) is the network's too, under its own.
    g = Resolve(kLayout, "pc.local", "frametop-mac-desktop", "network");
    CHECK(g.routed), CHECK(g.bitrate == 50000), CHECK(g.fps == 60);
    g = Resolve(kLayout, "mac.local", "frametop-mac-before", "network");
    CHECK(g.routed), CHECK(g.width == 1280), CHECK(g.height == 720), CHECK(g.fps == 90), CHECK(g.bitrate == 10000);
    g = Resolve(kLayout, "mac.local", "frametop-mac-before", "direct");
    CHECK(g.routed), CHECK(g.width == 1280), CHECK(g.height == 720), CHECK(g.fps == 90), CHECK(g.bitrate == 35000);
    g = Resolve(kLayout, "mac.local", "frametop-mac-desktop", "direct");   // (never the other way: the network's aren't the dongle's)
    CHECK(g.fps == 60), CHECK(g.bitrate == 15000);

    // An unknown host or client changes nothing.
    g = Resolve(kLayout, "other.local", "frametop-mac-desktop", "direct");
    CHECK(!g.routed), CHECK(g.fps == 60), CHECK(g.bitrate == 4000);
    g = Resolve(kLayout, "mac.local", "frametop-nobody", "direct");
    CHECK(!g.routed), CHECK(g.bitrate == 4000);

    // Out-of-range values are ignored, at either end, and only "direct" and "network" are routes.
    g = Resolve(kLayout, "mac.local", "frametop-mac-odd", "direct");
    CHECK(g.routed), CHECK(g.fps == 60), CHECK(g.bitrate == 4000);
    g = Resolve(kLayout, "mac.local", "frametop-mac-odd", "network");
    CHECK(g.routed), CHECK(g.fps == 60), CHECK(g.bitrate == 4000);

    // Values that aren't whole numbers, and a route that isn't an object, are ignored.
    g = Resolve(kLayout, "mac.local", "frametop-mac-wrong", "direct");
    CHECK(g.routed), CHECK(g.fps == 60), CHECK(g.bitrate == 4000);
    g = Resolve(kLayout, "mac.local", "frametop-mac-wrong", "network");
    CHECK(g.routed), CHECK(g.fps == 60), CHECK(g.bitrate == 4000);   // (routed by its direct route, which says nothing usable)

    // 0 kbit/s is kept: ft-stream then works out the default for the size and fps.
    g = Resolve(kLayout, "mac.local", "frametop-mac-default", "direct");
    CHECK(g.routed), CHECK(g.bitrate == 0);

    // A route's own size is the stream's, made even; without one the size passed stays.
    g = Resolve(kLayout, "mac.local", "frametop-mac-sized", "network");
    CHECK(g.routed), CHECK(g.width == 1920), CHECK(g.height == 1080), CHECK(g.bitrate == 9000), CHECK(g.fps == 60);
    g = Resolve(kLayout, "mac.local", "frametop-mac-desktop", "network");
    CHECK(g.routed), CHECK(g.width == 2560), CHECK(g.height == 1440);
    // A size out of range, with one number, or not a pair of whole numbers is ignored.
    g = Resolve(kLayout, "mac.local", "frametop-mac-sized", "direct");
    CHECK(g.routed), CHECK(g.width == 2560), CHECK(g.height == 1440);
    g = Resolve(kLayout, "mac.local", "frametop-mac-missized", "network");
    CHECK(g.routed), CHECK(g.width == 2560), CHECK(g.height == 1440);
    g = Resolve(kLayout, "mac.local", "frametop-mac-missized", "direct");
    CHECK(g.routed), CHECK(g.width == 2560), CHECK(g.height == 1440);

    // A missing or broken layout changes nothing.
    g = Resolve(nlohmann::json(), "mac.local", "frametop-mac-desktop", "direct");
    CHECK(!g.routed), CHECK(g.bitrate == 4000);
    g = Resolve(nlohmann::json::parse(R"({"hosts": {}})"), "mac.local", "frametop-mac-desktop", "direct");
    CHECK(!g.routed), CHECK(g.bitrate == 4000);
    g = Resolve(nlohmann::json::parse(R"({"hosts": [{"address": "mac.local", "displays": [
        {"client": "frametop-mac-desktop", "routes": "fast"}]}]})"), "mac.local", "frametop-mac-desktop", "direct");
    CHECK(!g.routed), CHECK(g.bitrate == 4000);

    // A host's route and direct addresses, as Route and WatchDirect read them.
    HostRoute r = HostRouteOf(kLayout, "mac.local");
    CHECK(r.known), CHECK(r.mode == "auto"), CHECK(r.direct.size() == 1 && r.direct[0] == "192.168.0.2");
    r = HostRouteOf(kLayout, "pc.local");  // no route: auto; no direct addresses
    CHECK(r.known), CHECK(r.mode == "auto"), CHECK(r.direct.empty());
    r = HostRouteOf(kLayout, "other.local");
    CHECK(!r.known), CHECK(r.mode == "auto"), CHECK(r.direct.empty());
    r = HostRouteOf(nlohmann::json(), "mac.local");
    CHECK(!r.known);
    r = HostRouteOf(nlohmann::json::parse(R"({"hosts": [{"address": "mac.local", "route": "network",
        "direct": ["192.168.0.2", 7, null, "10.0.0.2"]}]})"), "mac.local");
    CHECK(r.known), CHECK(r.mode == "network");
    CHECK(r.direct.size() == 2 && r.direct[0] == "192.168.0.2" && r.direct[1] == "10.0.0.2");  // strings only
    r = HostRouteOf(nlohmann::json::parse(R"({"hosts": [{"address": "mac.local", "route": 3, "direct": "x"}]})"),
                    "mac.local");
    CHECK(r.known), CHECK(r.mode == "auto"), CHECK(r.direct.empty());  // malformed: as if missing

    // A direct address takes the stream over only after answering kRerouteAnswers checks in a row.
    static_assert(kRerouteAnswers == 2, "the checks below assume two answers in a row");
    RerouteWatch w;
    CHECK(!w.Check(true));   // first answer: could be a link still coming up
    CHECK(!w.Check(false));  // gone again: start over
    CHECK(!w.Check(true));
    CHECK(w.Check(true));    // second in a row: move
    RerouteWatch quiet;
    for (int i = 0; i < 10; ++i) CHECK(!quiet.Check(false));

    // Only a stream of a host with route auto and a direct address watches for one.
    CHECK(WatchesDirect(HostRouteOf(kLayout, "mac.local")));
    CHECK(!WatchesDirect(HostRouteOf(kLayout, "pc.local")));     // nothing to watch
    CHECK(!WatchesDirect(HostRouteOf(kLayout, "other.local")));  // no entry
    for (const char *mode : {"network", "dongle", "sideways"}) {
        nlohmann::json one = {{"hosts", {{{"address", "mac.local"}, {"route", mode}, {"direct", {"192.168.0.2"}}}}}};
        CHECK(!WatchesDirect(HostRouteOf(one, "mac.local")));
    }

    // A stream back on the host's own address soon after a move waits before it watches again,
    // longer each time; a direct stream that lasted clears it.
    const int64_t s = 1'000'000'000LL, moved = 5000 * s;
    CHECK(RerouteHold({}, moved) == 0);                              // no move yet
    CHECK(RerouteHold({moved, 0}, moved + 30 * s) == kRerouteHoldFirstSeconds);
    CHECK(RerouteHold({moved, 60}, moved + 30 * s) == 120);
    CHECK(RerouteHold({moved, 240}, moved + 30 * s) == 480);
    CHECK(RerouteHold({moved, 480}, moved + 30 * s) == kRerouteHoldMaxSeconds);
    CHECK(RerouteHold({moved, kRerouteHoldMaxSeconds}, moved + 30 * s) == kRerouteHoldMaxSeconds);
    CHECK(RerouteHold({moved, 480}, moved + kRerouteSettledSeconds * s) == kRerouteHoldMaxSeconds);  // still soon
    CHECK(RerouteHold({moved, 480}, moved + (kRerouteSettledSeconds + 1) * s) == 0);  // the direct stream lasted
    CHECK(RerouteHold({moved, 480}, moved - s) == 0);                // a time from before a reboot
    CHECK(RerouteHold({moved, -5}, moved + s) == kRerouteHoldFirstSeconds);
    {   // a link lost within the minute each time: the moves thin out to one in ten minutes
        RerouteHistory h;
        int64_t now = moved, moves_at[6];
        for (int64_t &at : moves_at) {
            const int hold = RerouteHold(h, now);
            at = now + (hold + 2 * kRerouteCheckSeconds) * s;  // waits, then two answers in a row
            h = {at, hold};
            now = at + 30 * s;                                 // lost half a minute on
        }
        CHECK(moves_at[1] - moves_at[0] == (30 + 60 + 20) * s);
        CHECK(moves_at[5] - moves_at[4] == (30 + kRerouteHoldMaxSeconds + 20) * s);
    }

    // The history is a host's own file in the runtime folder, and nothing without one.
    CHECK(RerouteHistoryPath(nullptr, "mac.local").empty()), CHECK(RerouteHistoryPath("", "mac.local").empty());
    CHECK(RerouteHistoryPath("/run/user/1000", "mac.local") == "/run/user/1000/frametop-reroute-mac.local");
    CHECK(RerouteHistoryPath("/run/user/1000", "fe80::1%wl/../x") == "/run/user/1000/frametop-reroute-fe80__1_wl_.._x");
    CHECK(ReadRerouteHistory("").moved_ns == 0);
    WriteRerouteHistory("", {moved, 60});  // nowhere: nothing happens
    char dir[] = "/tmp/route-settings-test.XXXXXX";
    const bool made = mkdtemp(dir) != nullptr;
    CHECK(made);
    if (made) {
        const std::string path = RerouteHistoryPath(dir, "mac.local");
        CHECK(ReadRerouteHistory(path).moved_ns == 0);  // no file yet
        WriteRerouteHistory(path, {moved, 120});
        RerouteHistory back = ReadRerouteHistory(path);
        CHECK(back.moved_ns == moved), CHECK(back.hold_s == 120);
        for (const char *bad : {"", "soon\n", "-5 60\n", "5000 -1\n", "5000\n"}) {
            std::FILE *f = std::fopen(path.c_str(), "w");
            std::fputs(bad, f), std::fclose(f);
            back = ReadRerouteHistory(path);
            CHECK(back.moved_ns == 0), CHECK(back.hold_s == 0);  // a file that doesn't read is no history
        }
        std::remove(path.c_str()), rmdir(dir);
    }

    std::printf("route_settings_test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
