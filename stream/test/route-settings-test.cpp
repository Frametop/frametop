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
       "routes": {"network": {"size": [1920]}, "direct": {"size": "1920x1080"}}}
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
    g = Resolve(kLayout, "pc.local", "frametop-mac-desktop", "network");
    CHECK(!g.routed), CHECK(g.bitrate == 4000);
    g = Resolve(kLayout, "pc.local", "frametop-mac-desktop", "direct");
    CHECK(g.routed), CHECK(g.bitrate == 50000);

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
    CHECK(!g.routed), CHECK(g.bitrate == 4000);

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

    // A stream that left a direct address: the next one keeps off it for the wait, which starts there.
    {
        const RerouteHistory first = AfterLeaving({}, moved - 90 * s, moved);  // Route chose it: never moved
        CHECK(first.moved_ns == moved), CHECK(first.left_ns == moved), CHECK(first.hold_s == 0);
        CHECK(RerouteHold(first, moved + 3 * s) == kRerouteHoldFirstSeconds);
        CHECK(KeepsOffDirect(first, moved)), CHECK(KeepsOffDirect(first, moved + 59 * s));
        CHECK(!KeepsOffDirect(first, moved + 60 * s));                      // tried again after the wait
        CHECK(!KeepsOffDirect(first, moved - s));                           // from before a reboot
        CHECK(!KeepsOffDirect({}, moved)), CHECK(!KeepsOffDirect({moved, 60}, moved + s));  // moved there, not left
        // lost again soon after moving back: twice as long, and the host's other streams, a second later, no longer
        const RerouteHistory again = AfterLeaving({moved, 60}, moved + s, moved + 30 * s);
        CHECK(again.hold_s == 60), CHECK(RerouteHold(again, moved + 31 * s) == 120);
        const RerouteHistory other = AfterLeaving(again, moved + 2 * s, moved + 31 * s);
        CHECK(other.hold_s == 60), CHECK(RerouteHold(other, moved + 32 * s) == 120);
        CHECK(KeepsOffDirect(other, moved + 150 * s)), CHECK(!KeepsOffDirect(other, moved + 151 * s));
        // a link that had held, or was moved to long ago, starts over
        CHECK(AfterLeaving({moved, 480}, moved + s, moved + 700 * s).hold_s == 0);
        CHECK(AfterLeaving({moved, 480}, moved + 700 * s, moved + 730 * s).hold_s == 0);
    }

    // When a stream through a direct address leaves it: the link as made-up arrivals and answers, asked each 100 ms.
    {
        using Leave = DirectWatch::Leave;
        const int64_t ms = 1'000'000, t0 = 9000 * s;
        struct Link {
            DirectWatch w;
            int64_t arrived = 0, poor = 0;
            bool direct = true, own = true;
            int checks = 0;
            Leave At(int64_t now) {
                return w.Check(now, [&] { return arrived; }, poor, [&] { return ++checks, direct; }, [&] { return own; });
            }
            // Runs from..to; when it left (0: it didn't).
            int64_t Run(int64_t from, int64_t to, Leave want) {
                for (int64_t t = from; t <= to; t += 100'000'000)
                    if (const Leave l = At(t); l != Leave::No) return l == want ? t : -1;
                return 0;
            }
        };
        Link l;
        l.direct = false;
        CHECK(l.Run(t0, t0 + 20 * s, Leave::Gone) == 0), CHECK(l.checks == 0);  // still connecting
        l.arrived = t0;
        const int64_t left = l.Run(t0, t0 + 20 * s, Leave::Gone);
        CHECK(left == t0 + 2000 * ms);                                          // quiet 1 s, then 3 misses 0.5 s apart
        l = {};
        l.arrived = t0;                                                         // an idle desktop with no sound
        CHECK(l.Run(t0, t0 + 600 * s, Leave::Gone) == 0), CHECK(l.checks > 100 && l.checks < 310);
        l = {};
        l.arrived = t0, l.direct = l.own = false;                               // the host sleeps, or restarts
        CHECK(l.Run(t0, t0 + 60 * s, Leave::Gone) == 0);
        l.own = true;                                                           // and then only the network is back
        CHECK(l.Run(t0 + 60 * s, t0 + 70 * s, Leave::Gone) > 0);
        l = {};
        l.arrived = t0, l.direct = false;                                       // a hiccup: two misses, then a packet
        CHECK(l.Run(t0, t0 + 1600 * ms, Leave::Gone) == 0), CHECK(l.checks == 2);
        l.arrived = t0 + 1650 * ms;
        CHECK(l.Run(t0 + 1700 * ms, t0 + 3600 * ms, Leave::Gone) == 0);
        DirectWatch late;                                                       // a packet during the last check
        int64_t at = t0;
        for (int i = 0; i < 3; ++i)
            CHECK(late.Check(t0 + (1000 + 500 * i) * ms, [&] { return at; }, 0, [] { return false; },
                             [&] { return at = t0 + 2100 * ms, true; }) == Leave::No);

        l = {};                                                                 // pictures come, a third of them lost
        for (int64_t t = t0; t < t0 + 4900 * ms; t += 100 * ms) l.arrived = t, l.poor = t0, CHECK(l.At(t) == Leave::No);
        l.arrived = t0 + 5000 * ms;
        l.own = false;
        CHECK(l.At(t0 + 5000 * ms) == Leave::No);                               // nowhere to go
        l.own = true;
        CHECK(l.At(t0 + 5100 * ms) == Leave::No);                               // asked again 2 s on
        l.arrived = t0 + 7000 * ms;
        CHECK(l.At(t0 + 7000 * ms) == Leave::Poor);
        PoorLink p;                                                             // poor only while pictures come
        p.Picture(t0), p.Said(true, t0);
        CHECK(p.Since(t0 + 1000 * ms) == t0);
        CHECK(p.Since(t0 + 4000 * ms) == 0);                                    // a still desktop since: no word on it
        p.Picture(t0 + 60 * s);
        CHECK(p.Since(t0 + 61 * s) == t0 + 60 * s);                             // they come again: from the start
        p.Said(false, t0 + 62 * s), p.Picture(t0 + 62 * s);
        CHECK(p.Since(t0 + 62 * s) == 0);
        l = {};
        l.poor = 0;                                                             // good again before then
        for (int64_t t = t0; t < t0 + 60 * s; t += 100 * ms) l.arrived = t, CHECK(l.At(t) == Leave::No);
        CHECK(l.checks == 0);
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
        CHECK(back.moved_ns == moved), CHECK(back.hold_s == 120), CHECK(back.left_ns == 0);
        WriteRerouteHistory(path, {moved, 60, moved});
        back = ReadRerouteHistory(path);
        CHECK(back.moved_ns == moved), CHECK(back.hold_s == 60), CHECK(back.left_ns == moved);
        std::FILE *old = std::fopen(path.c_str(), "w");  // as written before left_ns
        std::fputs("5000 60\n", old), std::fclose(old);
        back = ReadRerouteHistory(path);
        CHECK(back.moved_ns == 5000), CHECK(back.hold_s == 60), CHECK(back.left_ns == 0);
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
