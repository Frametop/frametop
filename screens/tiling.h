// Where the dashboard's tiles go (screens/vrtiles.cpp's dashboard tiling; tilegrid.h holds their order and sizes).
//
// A command wall (user, 2026-11-17: "more in front as a command center ... like multiple monitors
// further away"; of the mockups, "Monitor desk"): the panels stand side by side round you,
// `radius` away, like monitors of different sizes on a desk. Each keeps its natural size, the same
// number of its pixels a degree as every other (`pxPerDeg`: text the same size on all of them),
// times its own size, which you set (user: "the user gets to choose how big a display should be
// and resize it"; no cap). The columns stand on a desk line `deskDeg` up from your eyes (below
// them): a column's bottom panel's lower edge on it, the panels above resting on the one under
// them, a gap between. The columns pack as close as their panels let them (Pack: a gap between
// panels that share some height, not between whole columns), the strip centred in front of you. A
// column's narrower panels lean against one edge of its widest (Lean: the way that packs the strip
// narrowest, else the strip's middle), so what room is left goes to the outside, not between monitors. A new panel goes on top of the lowest column once the desk is `wallDeg` wide
// (dashtiles.h's Board). Steam's menu is part of it (user, 2026-11-16: "the steam menu should ...
// be part of the tiling system"): a slot kept clear where it is (`reserveDeg` wide at
// `reserveAzDeg`), a split's worth of columns left of it and the rest right. The split is the
// grid's (tilegrid.h: inserts, drops and moves keep each column on its side), and with one the
// slot is always in the strip. Without one (none chosen yet: dashtiles.h's Board keeps one for
// each place the menu opens), the slot is there only when the strip centred in front of you would
// reach it, with the split that puts the strip's middle nearest in front of you. Past a full turn
// round you, or with a column reaching past kMaxTopDeg up (or down), everything shrinks until it fits.
//
// Every panel's corners are `radius` from the centre, not its middle (user, 2026-11-17: "make the
// distances of the displays be based off the edges and not the center ... some are wider than
// others"): laid out at the radius, each one then moves along its own line from the centre, and
// grows or shrinks with it, till its corners are there. Seen from the centre nothing changes (every
// span and gap is the same), but a wider panel comes nearer, and neighbours' corners meet at the
// same depth.
//
// Every tiled panel is flat: the spans here are a flat panel's, and a curved one reaches further
// round you than its column (user, 2026-11-17: tiles "should stay the same distance around each
// other, not overlap"; a desktop curved 1.5 m round ran 9 degrees into its neighbour).
// FlatWhileTiled keeps a panel's own curve while it's tiled and gives it back when it leaves.
//
// Angles in degrees. Azimuth is round you, 0 in front, positive to the right; elevation is up
// from your eyes' height. The group frame: origin at the sphere's centre (your head when the
// dashboard opened), -Z the way you faced then, +Y up, as SteamVR's axes are.
// Header only, no OpenVR, so its test runs anywhere.
#pragma once

#include "tilepack.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace tiling {

constexpr double kPi = 3.14159265358979323846;
inline double Rad(double deg) { return deg * kPi / 180; }
inline double Deg(double rad) { return rad * 180 / kPi; }

struct Tile {
    int id = 0;
    double widthM = 1.6, heightM = 0.9;   // its size with its middle at the wall: natural, times its own
    int align = 0;              // its shelf against the column's left edge (-1), right (+1), or as Lean says (0)
    bool row = false;           // starts a shelf, in a super wide display's column (tilewide.h)
    bool arc = false;           // curved round the arc (the centre display, vrtiles.cpp's ArcTile): as tall as ArcHeight
};

struct Column {
    std::vector<Tile> tiles;    // top to bottom
    int base = -1;              // the one on the desk (-1: the last): the ones after it hang under the desk line
    int Base() const { return base < 0 || base >= int(tiles.size()) ? int(tiles.size()) - 1 : base; }
};

struct Params {
    double radius = 2.7;        // metres: the wall's, the tiles' corners on it
    double deskDeg = -12;       // the desk line, up from your eyes: the bottom panels' lower edges
    double pxPerDeg = 48;       // a panel's natural size: this many of its pixels a degree (1920 wide: about 40)
    double gapDeg = 0.8;        // between columns, and between the panels in one (about 4 cm at 2.7 m)
    double wallDeg = 80;        // the desk this wide round you: a new panel goes on top of a column
    double backM = 0;           // your eyes this far in front of the wall's centre (FromEyes; a column's height as they see it: EyeElDeg)
    double maxSpanDeg = 360;    // the strip round you, gaps included, at most
    double reserveAzDeg = 0;    // Steam's menu, a slot kept clear when the strip would reach it: its middle
    double reserveDeg = 0;      // ...and its width (0: none; the strip is centred on 0 then)
    bool fit = false;           // fitted by size, no columns (tilefit.h; DASH_TILE_FIT)
};
constexpr double kMaxTopDeg = 80;   // no column reaches higher: the wall shrinks first

// A panel's natural size: metres a pixel at the wall, `pxPerDeg` of them a degree in its middle.
inline double MetresPerPx(const Params &p) { return 2 * p.radius * std::tan(Rad(1 / std::max(1.0, p.pxPerDeg)) / 2); }

// The command-center arc (user, 2026-11-19: "let's not make the tiles literally always be facing the
// center ... more like a command center view"): the wall's centre `backM` behind your eyes, so the
// tiles face a point behind you, like a curved wall of monitors, and more of them fit in a turn of
// the head. The wall, the desk, the gaps and the desk's width are given as your eyes see them (the
// wall `Eyes::radius` in front of you); these are them as the centre sees them.
struct Eyes {
    double radius = 2.7, deskDeg = -12, gapDeg = 0.8, wallDeg = 80;
};
inline void FromEyes(const Eyes &e, double backM, Params *p) {
    const double r = e.radius, c = r + backM, d = Rad(e.deskDeg);
    p->radius = c;
    p->deskDeg = Deg(std::atan2(r * std::sin(d), r * std::cos(d) + backM));
    p->gapDeg = e.gapDeg * r / c;
    p->wallDeg = e.wallDeg * r / c;
    p->backM = backM;
}
// A height round the wall's centre (straight ahead), as your eyes see it: FromEyes' desk line the
// other way round (user, 2026-11-19: a column capped round the centre stood four windows 90 degrees
// tall in front of you; scaled by r/c, one).
inline double EyeElDeg(const Params &p, double elDeg) {
    const double e = Rad(elDeg);
    return Deg(std::atan2(p.radius * std::sin(e), p.radius * std::cos(e) - p.backM));
}

struct Placed {
    int id = 0;
    int col = 0, row = 0;
    double azDeg = 0, elDeg = 0;          // its centre
    double widthM = 0, heightM = 0;       // its size, metres
    double distM = 0;                     // its middle from the centre (its corners: Params::radius)
    double az0 = 0, az1 = 0;              // its own span round you
    double el0 = 0, el1 = 0;              // its own span up, bottom to top
    bool below = false;                   // hanging under the desk line
    int lean = 0;                         // its shelf against its column's left edge (-1), right (+1), or centred
    bool narrow = false;                  // its shelf narrower than its column (so it can lean)
    int shelf = 0;                        // its shelf, from the desk line out, on its side of it
    bool starts = false;                  // it starts that shelf, as marked (Tile::row)
    bool wide = false;                    // its column's super wide display (WideRow)
};

struct Layout {
    std::vector<Placed> tiles;
    double az0 = 0, az1 = 0;              // the strip
    double el0 = 0, el1 = 0;              // the lowest panel's bottom (the desk line, none under it), and the tallest column's top
    double deskDeg = 0;                   // the desk line
    double shrink = 1;                    // 1, or less when it took more than a turn (or reached past kMaxTopDeg)
    int split = -1;                       // the columns left of Steam's slot (-1: no slot in the strip)
    double slotAz = 0;                    // ...the slot's middle (a drop left or right of it)
};

// A panel's curve (a cylinder's radius, 0 flat) while it's `tiled`, its own kept in `kept` until it
// isn't: true when `curve` changed. A curve given it while it's tiled (its curve button) is kept
// for later in the same way; one given it once it has left (grab that's) stays.
inline bool FlatWhileTiled(bool tiled, double *curve, double *kept) {
    if (tiled) {
        if (*curve <= 0) return false;
        *kept = *curve, *curve = 0;
        return true;
    }
    if (*kept <= 0) return false;
    const bool back = *curve <= 0;
    if (back) *curve = *kept;
    *kept = 0;
    return back;
}

// A panel laid out at `radius` (its middle there, facing the centre) moved along its line from the
// centre, its size with it, till its corners are at `radius`: the same spans seen from the centre.
inline void CornersOnSphere(double radius, Placed *pl) {
    const double u = pl->widthM / (2 * radius), v = pl->heightM / (2 * radius);
    const double f = 1 / std::sqrt(1 + u * u + v * v);
    pl->distM = radius * f, pl->widthM *= f, pl->heightM *= f;
}

// A panel `widthM` wide and `heightM` tall flat, curved round the arc at `radius` instead (Tile::arc): as
// long round it as the turn it would take flat, and so narrower than flat, and its height shrinks with it
// (its picture keeps its shape). Laid out at its flat height, the rows over and under a wide one stood
// degrees off it (user, 2026-12-06: "the tiled apps have massive gaps from the main display on the rows").
inline double ArcHeight(double radius, double widthM, double heightM) {
    return widthM > 0 && radius > 0 ? heightM * radius * 2 * std::atan2(widthM / 2, radius) / widthM : heightM;
}
// A tile's size laid out at `radius`, `k` times its own (Stack's, tilefit.h's and the board's).
inline void SizeAt(const Tile &t, double radius, double k, double *widthM, double *heightM) {
    *widthM = std::max(0.01, t.widthM) * k, *heightM = std::max(0.01, t.heightM) * k;
    if (t.arc) *heightM = ArcHeight(radius, *widthM, *heightM);
}

// A flat panel facing the centre at elevation `elDeg`, `widthM` x `heightM`: the angle round you
// its corners take. Its corners nearer the pole (its top ones above your eyes, its bottom ones
// below) are nearest the vertical axis, so they're the widest round you: half of it is
// atan2(w/2, r cos e - h/2 |sin e|). 180 when the panel reaches over the pole.
inline double SpanFor(double radius, double widthM, double heightM, double elDeg) {
    const double e = Rad(elDeg);
    const double depth = radius * std::cos(e) - heightM / 2 * std::fabs(std::sin(e));
    if (depth <= 1e-6) return 180;
    return std::min(180.0, Deg(2 * std::atan2(widthM / 2, depth)));
}
// `az` a turn either way to within half a turn of `centre` (a strip with Steam's slot off to one
// side can run past 180 degrees: an azimuth seen from the head is in -180..180).
inline double WrapNear(double az, double centre) { return az - 360 * std::round((az - centre) / 360); }

// A column's panels stacked at size `k` (index as its tiles): each one's span up, its size, and its
// span round you. Its base and the ones before it stand on the desk line, from the base up; the
// ones after it hang under it, from the desk line down (Column::base).
// Narrower panels share a shelf, side by side, while it fits across the column's widest
// (tilepack.h's Shelves), the first from the desk out on the left; a shelf is as tall as its
// tallest, and its panels stand on its bottom (hang from its top, under the desk line).
struct Stacked {
    double el0 = 0, el1 = 0, widthM = 0, heightM = 0, spanDeg = 0;
    double shelfDeg = 0;     // its shelf's span round you, gaps and all
    double inShelfDeg = 0;   // its middle from its shelf's
    double offDeg = 0;       // its middle from its column's, round you (Pack's lean)
    int align = 0;           // its shelf's (the first of its panels that says one: Tile::align)
    int shelf = 0;           // its shelf, counted from the desk line out, on its side of it
    int lean = 0;            // the way its shelf leans (Pack's: its align, else its column's)
    bool below = false;      // under the desk line
};
// A super wide display (user, 2026-11-23): twice as wide as it's tall, or more, and this wide or
// more as your eyes see it. Its column packs its shelves tighter (tilepack.h's kWideColumnDeg,
// kSqueeze), and a drop over or under it goes on the shelf there (tilewide.h).
constexpr double kWideAspect = 2, kWideDeg = 55;
inline bool Wide(const Params &p, double widthM, double heightM) {
    return heightM > 0 && widthM >= kWideAspect * heightM - 1e-9 && Deg(2 * std::atan2(widthM / 2, std::max(1e-6, p.radius - p.backM))) >= kWideDeg;
}
// A column's super wide display, its row (-1: its widest panel isn't one).
inline int WideRow(const Column &c, const Params &p) {
    int w = -1;
    for (int r = 0; r < int(c.tiles.size()); ++r)
        if (w < 0 || c.tiles[size_t(r)].widthM > c.tiles[size_t(w)].widthM) w = r;
    return w >= 0 && Wide(p, c.tiles[size_t(w)].widthM, c.tiles[size_t(w)].heightM) ? w : -1;
}
inline std::vector<Stacked> Stack(const Column &c, const Params &p, double k) {
    const bool wide = WideRow(c, p) >= 0;
    const int n = int(c.tiles.size()), b = c.Base();
    std::vector<Stacked> out(size_t(std::max(0, n)));
    std::vector<double> flat(out.size());
    double widest = 0;
    for (int i = 0; i < n; ++i) {
        const Tile &t = c.tiles[size_t(i)];
        Stacked &s = out[size_t(i)];
        SizeAt(t, p.radius, k, &s.widthM, &s.heightM);
        flat[size_t(i)] = Deg(2 * std::atan2(s.widthM / 2, p.radius));
        widest = std::max(widest, flat[size_t(i)]);
        s.below = i > b;
    }
    const double gap = p.gapDeg * k;
    // one side: `order` its rows from the desk line out, `dir` +1 up, -1 down
    const auto side = [&](const std::vector<int> &order, int dir) {
        std::vector<double> w;
        std::vector<bool> starts;
        for (const int r : order) w.push_back(flat[size_t(r)]), starts.push_back(wide && c.tiles[size_t(r)].row);
        const std::vector<int> shelf = tilepack::Shelves(w, gap, widest, wide, starts);
        double el = p.deskDeg - (dir < 0 ? gap : 0);
        for (size_t i = 0; i < order.size();) {
            size_t j = i;
            while (j < order.size() && shelf[j] == shelf[i]) ++j;
            // (a super wide display's: its panels as much smaller as it takes to stand across it, as
            // wide as they are up there, kSqueeze at most; a pass changes how high they reach, the
            // next one with that)
            double small = 1;
            for (int pass = 0; wide && pass < 4; ++pass) {
                double sum = 0;
                for (size_t m = i; m < j; ++m) {
                    const Stacked &s = out[size_t(order[m])];
                    const double h = Deg(2 * std::atan2(s.heightM / 2, p.radius));
                    sum += SpanFor(p.radius, s.widthM, s.heightM, el + dir * h / 2);
                }
                const double fit = std::min(1.0, (widest - double(j - i - 1) * gap) / std::max(1e-9, sum));
                const double q = std::max(fit, tilepack::kSqueeze / small);
                if (j - i < 2 || q > 1 - 1e-6) break;
                small *= q;
                for (size_t m = i; m < j; ++m) out[size_t(order[m])].widthM *= q, out[size_t(order[m])].heightM *= q;
            }
            double far = el, across = 0;
            int align = 0;
            for (size_t m = i; m < j; ++m) {
                Stacked &s = out[size_t(order[m])];
                s.shelf = shelf[m];
                const double h = Deg(2 * std::atan2(s.heightM / 2, p.radius));
                if (dir > 0) s.el0 = el, s.el1 = el + h, far = std::max(far, s.el1);
                else s.el1 = el, s.el0 = el - h, far = std::min(far, s.el0);
                s.spanDeg = SpanFor(p.radius, s.widthM, s.heightM, (s.el0 + s.el1) / 2);
                across += (m > i ? gap : 0) + s.spanDeg;
                if (align == 0) align = c.tiles[size_t(order[m])].align;
            }
            double x = -across / 2;
            for (size_t m = i; m < j; ++m) {
                Stacked &s = out[size_t(order[m])];
                s.shelfDeg = across, s.inShelfDeg = x + s.spanDeg / 2, s.align = align;
                x += s.spanDeg + gap;
            }
            el = far + dir * gap, i = j;
        }
    };
    std::vector<int> up, down;
    for (int r = b; r >= 0; --r) up.push_back(r);
    for (int r = b + 1; r < n; ++r) down.push_back(r);
    side(up, +1), side(down, -1);
    return out;
}

// The columns side by side at size `k`, left to right, with Steam's slot (`slot` wide, not scaled:
// it's Steam's size) before column `slotAt` (-1 or a 0 `slot`: none). As little room between them
// as can be (user, 2026-11-17: "very large gaps between the left and right sides of the displays
// ... as minimal space between the monitors as possible"): each panel keeps its own span round
// you, and each column comes as near the ones left of it as lets every panel in it keep a gap
// from every panel there it shares some height with (a gap up or down counts as sharing). So a
// wide or tall panel high in one column doesn't push a short neighbour's panels away at the desk.
// The slot reaches all the way up. `lean` (one a column, or none: all 0) says where a column's
// narrower panels go under its widest: -1 against its left edge, 0 centred, +1 its right.
struct Packed {
    std::vector<std::vector<Stacked>> stacks;   // each column's (Stack)
    std::vector<double> mid;                    // each column's middle, from the strip's left end
    double slotMid = -1;                        // the slot's (-1: none)
    double width = 0;                           // the strip, round you
    double top = 0;                             // the tallest column's top
    double bottom = 0;                          // the lowest panel's bottom
};
inline Packed Pack(const std::vector<Column> &cols, const Params &p, double k, double slot, int slotAt,
                   const std::vector<int> &lean = {}) {
    Packed out;
    out.top = out.bottom = p.deskDeg;
    const double gap = p.gapDeg * k;
    struct Box {
        double lo, hi, el0, el1;   // (round you from its column's middle)
    };
    std::vector<std::vector<Box>> placed;   // (the columns and the slot so far, left to right)
    std::vector<double> mids;
    const auto place = [&](const std::vector<Box> &boxes) {
        // (nothing past the strip's left end; left to right in order as every column has a panel on
        // the desk, which shares height with the ones before)
        double m = 0;
        for (const Box &b : boxes) m = std::max(m, -b.lo);
        for (size_t a = 0; a < placed.size(); ++a)
            for (const Box &x : placed[a])
                for (const Box &y : boxes)
                    if (x.el0 < y.el1 + gap - 1e-9 && y.el0 < x.el1 + gap - 1e-9) m = std::max(m, mids[a] + x.hi + gap - y.lo);
        for (const Box &b : boxes) out.width = std::max(out.width, m + b.hi);
        placed.push_back(boxes), mids.push_back(m);
        return m;
    };
    for (size_t c = 0; c <= cols.size(); ++c) {
        if (slot > 0 && int(c) == slotAt) out.slotMid = place({{-slot / 2, slot / 2, -1e9, 1e9}});
        if (c == cols.size()) break;
        out.stacks.push_back(Stack(cols[c], p, k));
        std::vector<Stacked> &st = out.stacks.back();
        double widest = 0;
        for (const Stacked &s : st) widest = std::max(widest, s.shelfDeg / 2);
        const int l = c < lean.size() ? lean[c] : 0;
        std::vector<Box> boxes;
        for (Stacked &s : st) {
            s.lean = s.align != 0 ? s.align : l;
            s.offDeg = s.lean * (widest - s.shelfDeg / 2) + s.inShelfDeg;
            boxes.push_back({s.offDeg - s.spanDeg / 2, s.offDeg + s.spanDeg / 2, s.el0, s.el1});
            out.top = std::max(out.top, s.el1), out.bottom = std::min(out.bottom, s.el0);
        }
        out.mid.push_back(place(boxes));
    }
    return out;
}

// Which way each column's narrower panels lean (Pack's `lean`; user, 2026-11-17, of a narrow panel
// centred under a wide one: room either side of it that only a short neighbour can use). Each
// column with panels of different widths starts leaning toward the strip's middle (what room is
// left goes to the strip's outside), and then takes whichever way, a column at a time, packs the
// strip narrower (a short neighbour tucked under the wide one's other side), till none does.
inline std::vector<int> Lean(const std::vector<Column> &cols, const Params &p) {
    std::vector<int> lean(cols.size(), 0);
    const Packed centred = Pack(cols, p, 1, 0, -1);
    std::vector<size_t> uneven;
    for (size_t c = 0; c < cols.size(); ++c) {
        double lo = 1e9, hi = 0;
        for (const Stacked &s : centred.stacks[c]) lo = std::min(lo, s.shelfDeg), hi = std::max(hi, s.shelfDeg);
        if (hi - lo < 1e-6) continue;
        const double d = centred.mid[c] - centred.width / 2;
        lean[c] = d < -1e-6 ? 1 : d > 1e-6 ? -1 : 0;
        if (const int w = WideRow(cols[c], p); w >= 0 && w == cols[c].Base()) lean[c] = 0;   // (over or under a super wide display: its middle)
        uneven.push_back(c);
    }
    double best = Pack(cols, p, 1, 0, -1, lean).width;
    for (int sweep = 0; sweep < 3; ++sweep) {   // (each sweep only ever narrower: a few at most)
        bool better = false;
        for (const size_t c : uneven)
            for (const int way : {-1, 0, 1}) {
                if (way == lean[c]) continue;
                std::vector<int> trial = lean;
                trial[c] = way;
                const double w = Pack(cols, p, 1, 0, -1, trial).width;
                if (w < best - 1e-6) best = w, lean = trial, better = true;
            }
        if (!better) break;
    }
    return lean;
}

// The strip packed at a size that fits: in a turn, with a gap where its ends would meet behind
// you, and under kMaxTopDeg. 1, or the largest smaller one that fits.
struct Fit {
    Packed packed;
    double k = 1;
};
inline Fit FitStrip(const std::vector<Column> &cols, const Params &p, double slot, int slotAt, const std::vector<int> &lean) {
    const auto fits = [&](const Packed &q, double k) { return q.width + p.gapDeg * k <= p.maxSpanDeg && q.top <= kMaxTopDeg && q.bottom >= -kMaxTopDeg; };
    Fit f;
    f.packed = Pack(cols, p, 1, slot, slotAt, lean);
    if (cols.empty() || fits(f.packed, 1)) return f;
    double lo = 0, hi = 1;   // (everything goes to nothing with k but the slot, at most half a turn: one fits)
    for (int i = 0; i < 24; ++i) {   // (to within 1e-7 of the size)
        const double mid = (lo + hi) / 2;
        (fits(Pack(cols, p, mid, slot, slotAt, lean), mid) ? lo : hi) = mid;
    }
    f.k = std::max(lo, 1e-3);
    f.packed = Pack(cols, p, f.k, slot, slotAt, lean);
    return f;
}

// `split`: the columns left of Steam's slot (the grid's: -1 for one not chosen yet).
inline Layout Arrange(const std::vector<Column> &cols, const Params &p, int split = -1) {
    Layout out;
    // Steam's slot: with a split, always; without, when the strip centred in front of you would
    // reach it (a gap's width short of it), with the split that puts the strip's middle nearest in
    // front of you (even columns round a slot in front: half each side; an odd one: the extra one right)
    const double slot = std::min(p.reserveDeg, p.maxSpanDeg / 2);
    const double slotAz = WrapNear(p.reserveAzDeg, 0);
    const std::vector<int> lean = Lean(cols, p);
    Fit f = FitStrip(cols, p, 0, -1, lean);
    const bool reserve =
        slot > 0 && !cols.empty() && (split >= 0 || std::fabs(slotAz) - slot / 2 < f.packed.width / 2 + p.gapDeg * f.k);
    int left = -1;
    if (reserve && split >= 0) {
        left = std::min(split, int(cols.size()));
        f = FitStrip(cols, p, slot, left, lean);
    } else if (reserve) {
        double best = 1e9;
        for (int j = 0; j <= int(cols.size()); ++j) {
            Fit g = FitStrip(cols, p, slot, j, lean);
            const double off = std::fabs(slotAz - g.packed.slotMid + g.packed.width / 2);
            if (off < best - 1e-9) best = off, left = j, f = std::move(g);
        }
    }
    const Packed &pk = f.packed;
    out.shrink = f.k;
    out.az0 = reserve ? slotAz - pk.slotMid : -pk.width / 2;   // (the slot where Steam's menu is, or the strip centred)
    out.az1 = out.az0 + pk.width;
    if (reserve) out.split = left, out.slotAz = slotAz;
    out.el0 = out.el1 = out.deskDeg = p.deskDeg;
    for (size_t c = 0; c < cols.size(); ++c) {
        const double mid = out.az0 + pk.mid[c];
        const std::vector<Stacked> &st = pk.stacks[c];
        const int wideRow = WideRow(cols[c], p);
        for (size_t r = 0; r < st.size(); ++r) {
            Placed pl;
            pl.id = cols[c].tiles[r].id, pl.col = int(c), pl.row = int(r);
            pl.el0 = st[r].el0, pl.el1 = st[r].el1;
            pl.azDeg = mid + st[r].offDeg;
            pl.az0 = pl.azDeg - st[r].spanDeg / 2, pl.az1 = pl.azDeg + st[r].spanDeg / 2;
            pl.elDeg = (pl.el0 + pl.el1) / 2;
            pl.widthM = st[r].widthM, pl.heightM = st[r].heightM;
            pl.below = st[r].below, pl.lean = st[r].lean, pl.shelf = st[r].shelf, pl.wide = int(r) == wideRow;
            pl.starts = wideRow >= 0 && cols[c].tiles[r].row;
            double widest = 0;
            for (const Stacked &s : st) widest = std::max(widest, s.shelfDeg);
            pl.narrow = st[r].shelfDeg < widest - 1e-6;
            CornersOnSphere(p.radius, &pl);
            out.el1 = std::max(out.el1, pl.el1), out.el0 = std::min(out.el0, pl.el0);
            out.tiles.push_back(pl);
        }
    }
    return out;
}

// The layout turned `deg` round you, all of it (dashtiles.h's Board keeps the strip where it was
// after a change this way: Arrange always centres it).
inline void Turn(Layout *l, double deg) {
    for (Placed &p : l->tiles) p.azDeg += deg, p.az0 += deg, p.az1 += deg;
    l->az0 += deg, l->az1 += deg, l->slotAz += deg;
}

// A panel's pose in the group frame, at `radius` from its centre and facing it: rows of a 3x4.
inline void Pose(double azDeg, double elDeg, double radius, double m[3][4]) {
    const double a = Rad(azDeg), e = Rad(elDeg);
    // Ry(-a) * Rx(e): pitched up by e, then turned right by a; +Z (the panel's front) at the centre.
    const double ca = std::cos(a), sa = std::sin(a), ce = std::cos(e), se = std::sin(e);
    const double r[3][3] = {{ca, -sa * se, -sa * ce}, {0, ce, -se}, {sa, ca * se, ca * ce}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m[i][j] = r[i][j];
    m[0][3] = radius * sa * ce;
    m[1][3] = radius * se;
    m[2][3] = -radius * ca * ce;
}

// A point (group frame) as azimuth and elevation from the centre.
inline void Direction(const double pt[3], double *azDeg, double *elDeg) {
    const double flat = std::hypot(pt[0], pt[2]);
    *azDeg = Deg(std::atan2(pt[0], -pt[2]));
    *elDeg = Deg(std::atan2(pt[1], flat));
}

}  // namespace tiling
