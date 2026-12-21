// One curve for the centre display, another beside it and another over and under it (screens/tilecurve.h): where the tiles go.
#include "../tilebend.h"
#include "../tilecurve.h"
#include "../tilefit.h"

#include <algorithm>
#include <cstdio>
#include <vector>

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}
static bool near(double a, double b, double eps = 1e-6) { return std::fabs(a - b) <= eps; }

struct V { double x, y, z; };
// A placed tile's point, `u` across and `v` up from its middle, halves of its size.
static V At(const double m[3][4], const tiling::Placed &p, double u, double v) {
    const double a = u * p.widthM / 2, b = v * p.heightM / 2;
    return {m[0][0] * a + m[0][1] * b + m[0][3], m[1][0] * a + m[1][1] * b + m[1][3], m[2][0] * a + m[2][1] * b + m[2][3]};
}
static double Dist(V a, V b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

int main() {
    using namespace tilecurve;
    tiling::Params p;
    tiling::FromEyes({1.4, -12, 0.8, 70}, 1.6, &p);   // (the centre's curve 3 m, 1.4 m away)
    p.reserveDeg = 0;
    // a wide centre with two over it, and two columns each side, one of them two high
    std::vector<tiling::Column> cols(5);
    int id = 0;
    const auto tile = [&](double w, double h) { return tiling::Tile{id++, w, h}; };
    cols[0].tiles = {tile(0.7, 0.45)};
    cols[1].tiles = {tile(0.6, 0.4), tile(0.8, 0.5)};
    cols[2].tiles = {tile(0.8, 0.4), tile(0.8, 0.4), tile(1.7, 0.6)};
    cols[3].tiles = {tile(0.8, 0.5)};
    cols[4].tiles = {tile(0.6, 0.4), tile(0.7, 0.45)};
    const int centre = 5;
    tiling::Layout l = tiling::Arrange(cols, p);
    const auto of = [&](int i) { for (const auto &t : l.tiles) if (t.id == i) return t; return tiling::Placed{}; };
    double mid = of(centre).azDeg;
    tiling::Turn(&l, -mid);

    const auto pose = [&](const Wall &s, int i, double m[3][4]) { const tiling::Placed t = of(i); Place(s, t, t.distM, m); };
    const auto same = [&](const Wall &a, const Wall &b, double eps) {
        bool ok = true;
        for (const auto &t : l.tiles) {
            double m[3][4], n[3][4];
            pose(a, t.id, m), pose(b, t.id, n);
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) ok = ok && near(m[r][c], n[r][c], eps);
        }
        return ok;
    };
    const Wall off = For(l, centre, p, 0, 0);
    check("not set: one curve, the sphere's own poses", !off.On() && !For(l, centre, p, 0, p.radius).On());
    check("the same as the centre's: one curve", !For(l, centre, p, p.radius, 0).On());
    check("next to the same: next to the same poses", same(off, For(l, centre, p, p.radius * 0.9999, 0), 1e-3));

    const Wall s = For(l, centre, p, 1.2, 0);
    check("the centre's section: its column and half a gap", s.On() && near(s.a0, -s.a1) && s.a1 > of(centre).az1 && s.a1 < of(centre).az1 + p.gapDeg);
    bool still = true;
    for (int i : {3, 4, 5}) {
        double m[3][4], n[3][4];
        pose(s, i, m), pose(off, i, n);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) still = still && near(m[r][c], n[r][c]);
    }
    check("the centre and the tiles over it stay on its curve", still);
    // the sides face you more: the angle between a tile's front and the way to your eyes (0, 0, -backM)
    const auto off_deg = [&](const Wall &q, int i) {
        double m[3][4];
        pose(q, i, m);
        const V e{-m[0][3], -m[1][3], -p.backM - m[2][3]};
        return Deg(std::acos((e.x * m[0][2] + e.y * m[1][2] + e.z * m[2][2]) / std::sqrt(e.x * e.x + e.y * e.y + e.z * e.z)));
    };
    check("the sides face you better than with one curve", off_deg(s, 0) < off_deg(off, 0) - 5 && off_deg(s, 2) < off_deg(off, 2) - 3 &&
                                                               off_deg(s, 6) < off_deg(off, 6) - 3);
    // neighbours along the desk: corner to corner, about the gap apart, and no two in each other
    const auto gap = [&](const Wall &q, int a, int b) {
        double m[3][4], n[3][4];
        pose(q, a, m), pose(q, b, n);
        return Dist(At(m, of(a), 1, -1), At(n, of(b), -1, -1));
    };
    for (double rs : {0.8, 1.2, 2.0, 5.0, 12.0}) {
        const Wall q = For(l, centre, p, rs, 0);
        bool ok = true;
        for (auto [a, b] : {std::pair{0, 2}, {2, 5}, {5, 6}, {6, 8}}) ok = ok && gap(q, a, b) > 0.005 && gap(q, a, b) < 0.14;
        char what[96];
        std::snprintf(what, sizeof what, "sides %.1f m: neighbours' lower corners meet, a gap apart", rs);
        check(what, ok);
        bool apart = true, size = true;
        for (const auto &t : l.tiles) {   // (each tile's own share of the turn: its corners within it)
            const int side = q.SideOf(t.azDeg);
            if (!side) continue;
            double m[3][4], x, z;
            pose(q, t.id, m);
            detail::Axis(q, side, &x, &z);
            for (int u : {-1, 1})
                for (int v : {-1, 1}) {
                    const V c = At(m, t, u, v);
                    const double h = tiling::WrapNear(Deg(std::atan2(c.x - x, -(c.z - z))), q.Heading(t.azDeg));
                    apart = apart && std::fabs(h - q.Heading(t.azDeg)) <= (t.az1 - t.az0) / 2 * q.rc / q.rs + 1e-6;
                }
            size = size && Dist(At(m, t, -1, 0), At(m, t, 1, 0)) > t.widthM - 1e-9;
        }
        std::snprintf(what, sizeof what, "sides %.1f m: each tile its own size, within its own share of the turn", rs);
        check(what, apart && size);
        bool rows = true;
        for (auto [low, high] : {std::pair{2, 1}, {8, 7}}) {   // (the row over: not in the one under it, nor far over it)
            double m[3][4], n[3][4];
            pose(q, low, m), pose(q, high, n);
            const V a = At(m, of(low), 0, 1), b = At(n, of(high), 0, -1);
            rows = rows && b.y > a.y - 1e-3 && b.y - a.y < 0.08;
        }
        std::snprintf(what, sizeof what, "sides %.1f m: the rows over stand on the ones under, neither in them nor off them", rs);
        check(what, rows);
        double worst = 0;
        for (const auto &t : l.tiles) {   // (let go where it was: the same place)
            double m[3][4], az, el;
            pose(q, t.id, m);
            const double pt[3] = {m[0][3], m[1][3], m[2][3]};
            Direction(q, pt, &az, &el);
            worst = std::max({worst, std::fabs(az - t.azDeg), std::fabs(el - t.elDeg)});
        }
        std::snprintf(what, sizeof what, "sides %.1f m: a tile's place back to its azimuth and elevation (within %.2f degrees)", rs, worst);
        check(what, worst < 1.5);
        const double join = q.a1;   // the wall's own line either side of the join
        double m[3][4], n[3][4];
        tiling::Placed t;
        t.widthM = t.heightM = 1e-6, t.distM = q.rc, t.az0 = join - 1e-5, t.az1 = join + 1e-5;
        t.azDeg = join - 1e-5, Place(q, t, q.rc, m);
        t.azDeg = join + 1e-5, t.az1 = t.azDeg + 1e-5, t.az0 = t.azDeg - 1e-5;
        t.widthM = 2 * q.rc * std::tan(Rad(1e-5)), Place(q, t, q.rc, n);
        check("...no step and no corner where the curves join", Dist({m[0][3], m[1][3], m[2][3]}, {n[0][3], n[1][3], n[2][3]}) < 1e-2 &&
                                                                    near(m[0][2], n[0][2], 1e-3) && near(m[2][2], n[2][2], 1e-3));
    }
    // the rows over and under: their own curve up and down
    check("rows next to the same curve: next to the same poses", same(off, For(l, centre, p, 0, p.radius * 0.9999), 2e-3));
{
        const Wall q = For(l, centre, p, 1.2, 1.0);
        double m[3][4], n[3][4];
        pose(q, 3, m), pose(q, 1, n);
        check("rows at tight sides lean toward you too, near as much as the centre's", n[1][2] < -0.05 && n[1][2] < 0.5 * m[1][2]);
    }
    for (double rs : {0.0, 1.2, 5.0})
        for (double rh : {0.5, 0.8, 1.2, 2.0, 12.0}) {
            const Wall q = For(l, centre, p, rs, rh), base = For(l, centre, p, rs, 0);
            char what[128];
            const auto say = [&](const char *about) { std::snprintf(what, sizeof what, "sides %.1f m, rows %.1f m: %s", rs, rh, about); return what; };
            double m[3][4], n[3][4];
            pose(q, centre, m), pose(base, centre, n);
            check(say("the centre display stays, its own size"), near(m[1][3], n[1][3]) && near(m[2][3], n[2][3]) && near(m[1][2], n[1][2]) && Fit(q, of(centre)) == 1);
            bool leans = true;
            for (int i : {3, 4, 1, 7}) {   // (front down toward you: more with a tighter curve, less with a flatter)
                pose(q, i, m), pose(base, i, n);
                leans = leans && (rh < p.radius ? m[1][2] < n[1][2] - 1e-4 : m[1][2] > n[1][2] + 1e-4 || rs > 0);
            }
            check(say("the rows over lean toward you more, or less"), leans);
            bool fits = true, within = true, touch = true;
            for (const auto &t : l.tiles) {
                const double f = Fit(q, t);
                fits = fits && f <= 1 && f >= 0.7;
                tiling::Placed g = t;
                g.widthM *= f, g.heightM *= f;
                pose(q, t.id, m);
                const int side = q.SideOf(t.azDeg);
                double x, z;
                detail::Axis(q, side, &x, &z);
                for (int u : {-1, 1})
                    for (int v : {-1, 1}) {
                        const V c = At(m, g, u, v);
                        const double h = tiling::WrapNear(Deg(std::atan2(c.x - x, -(c.z - z))), q.Heading(t.azDeg));
                        within = within && std::fabs(h - q.Heading(t.azDeg)) <= (t.az1 - t.az0) / 2 * q.rc / q.Radius(side) + 1e-6;
                    }
            }
            check(say("no tile grows, none under its smallest"), fits);
            check(say("each within its own share of the turn"), within);
            for (auto [low, high] : {std::pair{2, 1}, {8, 7}, {5, 3}, {5, 4}}) {   // (a row's bottom edge at the top of the one under: in it or off it)
                tiling::Placed a = of(low), b = of(high);
                a.widthM *= Fit(q, a), a.heightM *= Fit(q, a), b.widthM *= Fit(q, b), b.heightM *= Fit(q, b);
                pose(q, low, m), pose(q, high, n);
                const V at = At(m, a, 0, 1), bt = At(n, b, 0, -1);
                const double ax = std::hypot(at.x, at.z), bx = std::hypot(bt.x, bt.z);
                touch = touch && bt.y - at.y > -0.005 && bt.y - at.y < 0.1 && (low == 5 || std::fabs(ax - bx) < 0.15);
            }
            check(say("each row stands on the one under, not in it"), touch);
            double worst = 0;
            for (const auto &t : l.tiles) {
                double az, el;
                pose(q, t.id, m);
                const double pt[3] = {m[0][3], m[1][3], m[2][3]};
                Direction(q, pt, &az, &el);
                worst = std::max({worst, std::fabs(az - t.azDeg), std::fabs(el - t.elDeg)});
            }
            std::snprintf(what, sizeof what, "sides %.1f m, rows %.1f m: places back to theirs (within %.2f degrees)", rs, rh, worst);
            check(what, worst < 2);
        }
    {   // the desk well under your eyes (the centre's top edge too): the rows lean in from that edge, not from eye height
        tiling::Params low;
        tiling::FromEyes({1.6, -23, 0.8, 70}, 1.3, &low);
        tiling::Layout k = tiling::Arrange(cols, low);
        tiling::Turn(&k, -tiling::Layout(k).tiles[0].azDeg);
        const auto at = [&](int i) { for (const auto &t : k.tiles) if (t.id == i) return t; return tiling::Placed{}; };
        const Wall q = For(k, centre, low, 0.8, 0.8), b = For(k, centre, low, 0.8, 0);
        double m[3][4], n[3][4];
        Place(q, at(3), at(3).distM, m), Place(b, at(3), at(3).distM, n);
        check("the desk under your eyes: its rows lean from the centre's top edge", at(centre).el1 < 0 && m[1][2] < n[1][2] - 0.1);
        Place(q, at(centre), at(centre).distM, m), Place(b, at(centre), at(centre).distM, n);
        check("...the centre as it was", near(m[1][2], n[1][2]) && near(m[1][3], n[1][3]));
        const tiling::Placed lo = at(centre), hi = at(3);
        Place(q, lo, lo.distM, m), Place(q, hi, hi.distM, n);
        tiling::Placed small = hi;
        small.widthM *= Fit(q, hi), small.heightM *= Fit(q, hi);
        const double up = At(n, small, 0, -1).y - At(m, lo, 0, 1).y;
        check("...and the row stands on it", up > -0.005 && up < 0.08);
        double az, el;
        const double pt[3] = {n[0][3], n[1][3], n[2][3]};
        Direction(q, pt, &az, &el);
        check("...and its place back to its own", std::fabs(tiling::WrapNear(az, hi.azDeg) - hi.azDeg) < 1 && std::fabs(el - hi.elDeg) < 2);
    }
    {   // curved tiles side by side, tall ones, on sides flatter and tighter than the centre: they don't cross
        // (council, 2026-12-20: bent round the centre's circle they ran 8 cm into each other at 6 m)
        tiling::Params t;
        t.radius = 2.7, t.deskDeg = -30;
        std::vector<tiling::Column> tall(5);
        for (int i = 0; i < 5; ++i) tall[size_t(i)].tiles.push_back({i, 1.8, 3.2});
        const tiling::Layout k = tiling::Arrange(tall, t);
        for (const double rs : {6.0, 2.7, 1.8, 1.0})
            for (const double set : {0.0, 1.0}) {   // (the wall's radius, and one set by hand)
                const Wall q = For(k, 2, t, rs, 0);
                double least = 1, most = -1;
                for (int i = 0; i < 4; ++i) {
                    // each one's edge toward the other, at its middle's height, seen from the middle of the circle
                    // they stand on (the centre's and its neighbour meet where the two circles do)
                    const auto edge = [&](int id, int side) {
                        const tiling::Placed &o = k.tiles[size_t(id)];
                        const tilebend::Bend b = Bent(q, o, set, 100);
                        const double a = b.width / 2 / b.radius, x = side * b.radius * std::sin(a), z = b.radius * (1 - std::cos(a)) - b.back;
                        double m[3][4];
                        Place(q, o, o.distM, m);
                        return V{m[0][0] * x + m[0][2] * z + m[0][3], 0, m[2][0] * x + m[2][2] * z + m[2][3]};
                    };
                    const V a = edge(i, 1), b = edge(i + 1, -1);
                    const double h = Rad((q.Heading(k.tiles[size_t(i)].azDeg) + q.Heading(k.tiles[size_t(i) + 1].azDeg)) / 2);
                    const double gap = (b.x - a.x) * std::cos(h) + (b.z - a.z) * std::sin(h);
                    least = std::min(least, gap), most = std::max(most, gap);
                }
                char what[160];
                std::snprintf(what, sizeof what, "curved side by side, sides %.1f m, %s: gaps %.3f to %.3f m", rs, set > 0 ? "1 m set by hand" : "the wall's", least, most);
                check(what, least > 0.01 && most < 0.08);
            }
    }
    {   // curved tiles in rows, on sides and rows with a curve of their own: as big in one row as in another, a resize let go
        // where it was changes nothing, and the rows keep apart (council, 2026-12-20: upper ones came out a tenth to
        // a quarter too big, 5 degrees into the row under them, and grew each time they were let go)
        tiling::Params t;
        t.radius = 2.7, t.deskDeg = -9.6;
        const auto layout = [&](double rs, double set) {
            std::vector<tiling::Column> rows(5);
            for (int i = 0; i < 5; ++i) {
                rows[size_t(i)].base = 1;
                const double wall = i == 2 || rs <= 0 ? t.radius : rs;
                for (int r = 0; r < 3; ++r) {
                    tiling::Tile o{10 * r + i, 1.6, 0.9};
                    o.curve = {set > 0 ? set : wall, set > 0 ? 100 : tilebend::kMaxDeg, wall};
                    rows[size_t(i)].tiles.push_back(o);
                }
            }
            return tiling::Arrange(rows, t);
        };
        // a point of a tile's top (1) or bottom (-1) edge, `u` along it (-1..1): its elevation from the wall's centre
        const auto el = [&](const Wall &q, const tiling::Placed &o, const tilebend::Bend &b, int top, double u) {
            const double a = b.radius > 0 ? u * b.width / 2 / b.radius : 0, h = b.width * 0.9 / 1.6 * top / 2;
            const double x = b.radius > 0 ? b.radius * std::sin(a) : u * b.width / 2, z = b.radius > 0 ? b.radius * (1 - std::cos(a)) - b.back : 0;
            double m[3][4];
            Place(q, o, o.distM, m);
            V at{};
            at.x = m[0][0] * x + m[0][1] * h + m[0][2] * z + m[0][3], at.y = m[1][0] * x + m[1][1] * h + m[1][2] * z + m[1][3];
            at.z = m[2][0] * x + m[2][1] * h + m[2][2] * z + m[2][3];
            return Deg(std::atan2(at.y, std::hypot(at.x, at.z)));
        };
        // the least room between a column's rows, against the same in one curve all round
        const auto room = [&](double rs, double rh, double set, double *size, double *grown, double *shrunk) {
            tiling::Layout k = layout(rs, set);
            const double loosened = For(k, 12, t, rs, rh).rs;   // (laid out again for it, as vrtiles.cpp's RetileDash does)
            if (rs > 0) k = layout(loosened, set);
            const Wall q = For(k, 12, t, rs, rh);
            double least = 90;
            *size = *grown = *shrunk = 0;
            for (const auto &o : k.tiles) {
                const tilebend::Bend b = Bent(q, o, set, 100);
                const auto level = std::find_if(k.tiles.begin(), k.tiles.end(), [&](const auto &e) { return e.id == 10 + o.id % 10; });
                *size = std::max(*size, std::fabs(b.width / Fit(q, o) / (Bent(q, *level, set, 100).width / Fit(q, *level)) - 1));
                *grown = std::max(*grown, std::fabs(Grown(q, o, set, 100, b.width) - 1));
                *shrunk = std::max(*shrunk, Grown(q, o, set, 100, 0.95 * b.width));
                for (const auto &under : k.tiles)
                    if (under.id == o.id + 10)
                        for (const double u : {-1.0, 0.0, 1.0})
                            least = std::min(least, el(q, o, b, -1, u) - el(q, under, Bent(q, under, set, 100), 1, u));
            }
            return least;
        };
        for (const double set : {0.0, 1.0}) {
            double size, grown, shrunk;
            const double one = room(0, 0, set, &size, &grown, &shrunk);
            for (const double rs : {0.0, 6.0, 1.5})
                for (const double rh : {0.0, 3.0}) {
                    const double least = room(rs, rh, set, &size, &grown, &shrunk);
                    char what[200];
                    std::snprintf(what, sizeof what, "curved in rows, sides %.1f m, rows leaning %.1f m, %s: %.2f degrees apart at least (one curve: %.2f), sizes within %.1f%%",
                                  rs, rh, set > 0 ? "1 m set by hand" : "the wall's", least, one, 100 * size);
                    check(what, least > one - 0.3 && size < 0.02);
                    check("...let go where it was: as big; smaller: smaller", grown < 1e-9 && shrunk < 0.97);
                }
        }
    }
    {   // wide curved neighbours in a row over your eyes: their top corners, the farthest round, keep apart as flat ones' do
        // (council, 2026-12-20: 3 to 14 cm into each other), packed in columns and fitted together
        const auto apart = [&](double wide, int rows, double rs, double set, bool fit) {   // (metres, the least of a row; set < 0: flat)
            double side = rs, least = 9;
            for (int pass = 0; pass < 2; ++pass) {   // (again with the sides as they came out, as vrtiles.cpp's RetileDash does)
                tiling::Params t;
                t.fit = fit;
                std::vector<tiling::Column> cols(3);
                for (int i = 0; i < 3; ++i)
                    for (int r = 0; r < rows; ++r) {
                        const double wall = i == 1 || side <= 0 ? t.radius : side;
                        tiling::Tile o{10 * r + i, wide, wide * 9 / 16};
                        if (set >= 0) o.curve = {set > 0 ? set : wall, set > 0 ? 100 : tilebend::kMaxDeg, wall};
                        cols[size_t(i)].base = rows - 1, cols[size_t(i)].tiles.push_back(o);
                    }
                const tiling::Layout k = fit ? tilefit::Fit(cols, t) : tiling::Arrange(cols, t);
                const Wall q = For(k, 10 * (rows - 1) + 1, t, rs, 0);
                side = q.Sides() ? q.rs : 0;
                least = 9;
                double top = -90;   // (the highest of a row it compared)
                for (const auto &a : k.tiles)
                    for (const auto &b : k.tiles) {
                        if (std::min(a.el1, b.el1) - std::max(a.el0, b.el0) < 0.5 * (a.el1 - a.el0) || b.azDeg <= a.azDeg || b.azDeg - a.azDeg > 0.75 * (a.az1 - a.az0 + b.az1 - b.az0)) continue;
                        const auto corner = [&](const tiling::Placed &o, int way) {
                            const tilebend::Bend n = set < 0 ? tilebend::Bend{0, o.widthM * Fit(q, o), 0} : Bent(q, o, set, 100);
                            const double turn = n.radius > 0 ? n.width / 2 / n.radius : 0, h = n.width * 9 / 32;
                            const double x = way * (n.radius > 0 ? n.radius * std::sin(turn) : n.width / 2), z = n.radius * (1 - std::cos(turn)) - n.back;
                            double m[3][4];
                            Place(q, o, o.distM, m);
                            return V{m[0][0] * x + m[0][1] * h + m[0][2] * z + m[0][3], 0, m[2][0] * x + m[2][1] * h + m[2][2] * z + m[2][3]};
                        };
                        const V l = corner(a, 1), r = corner(b, -1);
                        const double face = Rad((q.Heading(a.azDeg) + q.Heading(b.azDeg)) / 2);
                        least = std::min(least, (r.x - l.x) * std::cos(face) + (r.z - l.z) * std::sin(face)), top = std::max(top, a.el1);
                    }
                if (!fit && top < k.el1 - 10) check("...its top row compared", false);
            }
            return least;
        };
        for (const bool fit : {false, true})
            for (const double wide : {1.5, 3.0})
                for (const int rows : {2, 3})
                    for (const double rs : {0.0, 2.0, 3.0, 6.0}) {
                        if (wide * rows > 6) continue;   // (up at the pole: nobody has three rows of these)
                        const double flat = apart(wide, rows, rs, -1, fit), wall = apart(wide, rows, rs, 0, fit), hand = apart(wide, rows, rs, 1, fit);
                        char what[200];
                        std::snprintf(what, sizeof what, "%.1f m wide in %d rows, sides %.1f m%s: top corners %.1f cm apart curved, %.1f at 1 m (flat: %.1f)", wide, rows, rs,
                                      fit ? ", fitted" : "", 100 * wall, 100 * hand, 100 * flat);
                        check(what, std::min(wall, hand) > std::min(0.005, flat - 0.02));
                    }
    }
    check("a tight side curve stops before it closes behind you", For(l, centre, p, 0.2, 0).rs > 0.2 &&
              For(l, centre, p, 0.2, 0).Heading(l.az1) <= kMaxHeadingDeg + 1e-6 && For(l, centre, p, 0.2, 0).Heading(l.az0) >= -kMaxHeadingDeg - 1e-6);
    check("no centre display: the sides part straight ahead", near(For(l, 99, p, 1.2, 0).a0, 0) && near(For(l, 99, p, 1.2, 0).a1, 0));
    p.fit = true;
    check("no columns: the centre's own span", near(For(l, 0, p, 1.2, 0).a0, of(0).az0 - p.gapDeg / 2));
    std::printf(failed ? "%d FAILED\n" : "all ok\n", failed);
    return failed ? 1 : 0;
}
