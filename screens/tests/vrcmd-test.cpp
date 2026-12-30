// ft_vr_command's parser (screens/vrcmd.h): which command a line is, its arguments, and
// the order the first match wins in, as ft-screens has always read them; and which handler
// group runs each.
#include "../vrcmd.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <cstring>

using namespace vrcmd;

static int failed = 0;
static void check(const char *what, bool ok) {
    failed += !ok;
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}
static Verb V(const char *cmd) {
    Cmd c;
    return Parse(cmd, c);
}
static bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

int main() {
    Cmd c;
    // Every verb, from a line as its sender writes it.
    struct { const char *cmd; Verb verb; } lines[] = {
        {"place 1 0.5 1.2 -2 10 -5 0", Place}, {"width 2 1.6", Width}, {"curve 1 on", CurveOnOff},
        {"curve 1 off", CurveOnOff}, {"curve 1 2.5", Curve}, {"pin all head", Pin}, {"unpin 3", Unpin},
        {"get 1", Get}, {"screens", Screens}, {"universe", Universe}, {"head", Head}, {"reach", Reach},
        {"visibility auto", Visibility}, {"wrist 0.8", Wrist}, {"gesture left 0.5", Gesture},
        {"gamepadpill", GamepadPill}, {"concealed", Concealed}, {"conceal 2", ConcealReveal},
        {"reveal all", ConcealReveal}, {"hide", HideShowToggle}, {"show", HideShowToggle},
        {"toggle", HideShowToggle}, {"pause on", Pause}, {"ingames hide", InGames},
        {"steamvrmode 1 0 1", SteamvrMode}, {"controllers on", Controllers}, {"padmode off grips", PadMode},
        {"handsetting HANDS_PALM_MENU 1", HandSetting}, {"spindistance 1.2", SpinDistance},
        {"hands hand controller 1", Hands}, {"steamvr 12 dashboard", SteamvrList}, {"typing 1 0", Typing},
        {"calpanel 1", CalPanel}, {"ray 0 1", Ray}, {"handinput force", HandInput}, {"palmmenu state", PalmMenu},
        {"grabthat off", GrabThat}, {"cutouts matte mesh", Cutouts}, {"wallpaper on", Wallpaper}, {"float 5 0.0008 0 0 1280 800 30", Float},
        {"hold 5 250", Hold}, {"unfloat 5", Unfloat}, {"pose 5 1 0 0 0 0 1 0 1.6 0 0 1 -1", Pose},
        {"sub 5 1 10 20 300 200", Sub}, {"sub 5 1 off", Sub}, {"minimized 5 1", Minimized},
        {"moving 5 1", Moving}, {"torn 5 100 200", Torn}, {"carry toggle", CarryToggle}, {"carry take 5", CarryTake},
        {"carryturn 1.5 -2", CarryTurn}, {"carry 5", Carry}, {"up", Up},
        {"windowdrag meta move resize none", WindowDrag}, {"appkeys 5", AppKeys}, {"mouselock", MouseLock}, {"mouselock toggle", MouseLock}, {"mouselock cursor 1 0 0 1 1", MouseLock}, {"pulled 103 0.5 0.02 7", Pulled}, {"spin 30", Spin},
        {"shift 0.25 -1.5 30", Shift}, {"shift back", ShiftBack}, {"recentre 1 0.00", Recentre},
        {"arrangedfrom", ArrangedFrom}, {"arrangedfrom 0.5000 1.6000 -0.2000 25.00", ArrangedFrom},
        {"anchor focused toggle", Anchor}, {"stay 2 on", Stay}, {"tile left", Tile}, {"tiles", Tiles},
        {"tiles set 1 tile 0 0 0 1 1 1 0", Tiles}, {"floatapp 5 org.kde.dolphin", FloatApp},
        {"barside 2 left", BarSide}, {"barside 2 menu", BarSide}, {"curveset 1 1.5", CurveSet}, {"curveset 1 0", CurveSet},
        {"sizelock 2 on", SizeLock}, {"sizelock 2 off", SizeLock},
        {"gamefloat 2 on", GameFloat}, {"gamefloat 2 off", GameFloat},
        {"shortcuts 101 on dody", Shortcuts}, {"shortcuts 5 off Helio Glass", Shortcuts}, {"shortcuts 1 none", Shortcuts},
        {"front 2", Front}, {"debug", Debug}, {"state", State},
    };
    bool all = true;
    for (auto &l : lines)
        if (V(l.cmd) != l.verb) all = false, std::printf("      %s -> %d, not %d\n", l.cmd, V(l.cmd), l.verb);
    check("every verb, from a line as its sender writes it", all);
    check("unknown and empty lines are Unknown", V("frobnicate 1") == Unknown && V("") == Unknown);

    // Arguments land in their fields.
    check("place: screen and pose",
          Parse("place 2 0.5 1.2 -2 10 -5 3", c) == Place && c.n == 2 && near(c.x, 0.5) && near(c.y, 1.2) &&
              near(c.z, -2) && near(c.yaw, 10) && near(c.pitch, -5) && near(c.roll, 3));
    c = {};
    { Cmd p; check("pulled: screen, where held and the pull's number", Parse("pulled 103 0.25 0.75 7", p) == Pulled && p.n == 103 &&
          near(p.x, 0.25) && near(p.y, 0.75) && p.seq == 7); }
    { Cmd p; check("pulled without a number: seq 0 (refused)", Parse("pulled 103 0.25 0.75", p) == Pulled && p.seq == 0); }
    check("pin: two words scan 2", Parse("pin 1 left", c) == Pin && c.got == 2 && !std::strcmp(c.word, "1") &&
                                       !std::strcmp(c.hand, "left"));
    c = {};
    check("pin: the dashboard", Parse("pin 2 dashboard", c) == Pin && c.got == 2 && !std::strcmp(c.word, "2") &&
                                    !std::strcmp(c.hand, "dashboard"));
    c = {};
    check("pin: with a relative pose scans 14",
          Parse("pin all head 1 0 0 0 0 1 0 0 0 0 1 -1.5", c) == Pin && c.got == 14 && near(c.r[11], -1.5));
    c = {};
    check("pose: screen and 12 numbers", Parse("pose 5 1 0 0 0.1 0 1 0 1.6 0 0 1 -1", c) == Pose && c.n == 5 &&
                                             near(c.r[3], 0.1f) && near(c.r[7], 1.6f) && near(c.r[11], -1));
    c = {};
    check("float: its rectangle", Parse("float 6 0.0008 1 2 1280 800 30", c) == Float && c.n == 6 &&
                                      near(c.w, 0.0008) && c.x0 == 1 && c.y0 == 2 && c.w0 == 1280 && c.h0 == 800 &&
                                      c.t0 == 30);
    c = {};
    check("sub off: no rectangle, word off", Parse("sub 6 2 off", c) == Sub && c.n == 6 && c.k0 == 2 &&
                                                 !std::strcmp(c.word, "off") && c.w0 == 0);
    c = {};
    check("hands: both sides and allowed", Parse("hands off hand 0", c) == Hands && !std::strcmp(c.sl, "off") &&
                                               !std::strcmp(c.sr, "hand") && c.n == 0);
    c = {};
    check("handsetting: key and value", Parse("handsetting HANDS_GRAB_THAT 0", c) == HandSetting &&
                                            !std::strcmp(c.key, "HANDS_GRAB_THAT") && !std::strcmp(c.word, "0"));
    c = {};
    check("steamvrmode: three numbers", Parse("steamvrmode 1 2 3", c) == SteamvrMode && c.pad == 1 && c.app == 2 &&
                                            c.mine == 3 && c.steamTheater == 0 && c.gameTheater == 0);
    c = {};
    check("steamvrmode: Steam's page in theater, the fourth", Parse("steamvrmode 0 0 0 1", c) == SteamvrMode &&
                                                                 c.steamTheater == 1);
    c = {};
    check("steamvrmode: the game in SteamVR's theater, the fifth", Parse("steamvrmode 0 7 0 0 7", c) == SteamvrMode &&
                                                                     c.app == 7 && c.steamTheater == 0 && c.gameTheater == 7 && c.padHands == 0);
    c = {};
    check("steamvrmode: each hand's gamepad mode and the laser, the sixth", Parse("steamvrmode 0 7 0 0 7 6", c) == SteamvrMode &&
                                                                               c.gameTheater == 7 && c.padHands == 6);

    // The order, and prefixes, as they have always been.
    c = {};
    check("curve 1 1.5: not on/off, a number (word keeps its scan)",
          Parse("curve 1 1.5", c) == Curve && near(c.w, 1.5) && !std::strcmp(c.word, "1.5"));
    check("curve 1 maybe: neither", V("curve 1 maybe") == Unknown);
    check("curve with a long word: %7s stops at 7, so not off", V("curve 1 offoffoff") == Unknown);
    check("pin with one word is no pin", V("pin all") == Unknown);
    check("head is a prefix: headset is head", V("headset") == Head);
    check("reach is the whole word", V("reach") == Reach && V("reaches") == Unknown && V("reach 1") == Unknown && GroupOf(Reach) == ReadoutGroup);
    check("screens and state are prefixes", V("screens please") == Screens && V("statex") == State);
    check("concealed before conceal", V("concealed 2") == Concealed);
    check("hide, show, toggle are prefixes", V("hidex") == HideShowToggle && V("toggled") == HideShowToggle);
    check("hold needs its two numbers", V("hold 1 2") == Hold && V("hold") == Unknown);
    check("spindistance is no spin; spin needs its space", V("spindistance x") == Unknown && V("spin") == Unknown);
    c = {};
    check("shift 0.25 -1.5 30: across, along, degrees", Parse("shift 0.25 -1.5 30", c) == Shift && near(c.x, 0.25) && near(c.z, -1.5) && near(c.yaw, 30) && ShiftOk(c));
    check("shift needs its three numbers and no more", V("shift 1 2") == Unknown && V("shift 1 2 3 4") == Unknown && V("shift a b c") == Unknown && V("shift") == Unknown);
    check("shift back is exact", V("shift back") == ShiftBack && V("shift back 1") == Unknown && V("shift backwards") == Unknown);
    bool refused = true;
    c = {};
    check("padmode off: its why", Parse("padmode off grips", c) == PadMode && !std::strcmp(c.word, "grips"));
    std::strcpy(c.word, "stale");
    check("padmode off: no why is none, not the last command's", Parse("padmode off", c) == PadMode && !c.word[0]);
    check("padmode with anything else is unknown", V("padmode on") == Unknown && V("padmode offline") == Unknown);

    for (const char *bad : {"shift nan 0 0", "shift 0 inf 0", "shift 0 0 nan", "shift 5001 0 0", "shift 0 -5001 0", "shift 0 0 361", "shift 0 0 -361"})
        refused &= Parse(bad, c) == Shift && !ShiftOk(c);
    check("a shift too far, more than a turn, or of no number is refused", refused);
    check("...and one at the limits is taken", Parse("shift 5000 -5000 -360", c) == Shift && ShiftOk(c));
    c = {};
    check("arrangedfrom 0.5 1.6 -0.2 25: told, a head's place and yaw", Parse("arrangedfrom 0.5 1.6 -0.2 25", c) == ArrangedFrom && c.got == 4 &&
          near(c.x, 0.5) && near(c.y, 1.6) && near(c.z, -0.2) && near(c.yaw, 25) && ArrangedFromOk(c) && GroupOf(ArrangedFrom) == SpinGroup);
    check("arrangedfrom alone asks, whatever the last command scanned", Parse("arrangedfrom", c) == ArrangedFrom && c.got == 0);
    check("arrangedfrom takes its four numbers or none", V("arrangedfrom 1 2 3") == Unknown && V("arrangedfrom 1 2 3 4 5") == Unknown &&
          V("arrangedfromx") == Unknown && V("arrangedfrom a b c d") == Unknown && V("arrangedfrom1 2 3 4") == Unknown);
    refused = true;
    for (const char *bad : {"arrangedfrom nan 1.6 0 0", "arrangedfrom 0 inf 0 0", "arrangedfrom 0 1.6 nan 0", "arrangedfrom 0 1.6 0 nan",
                            "arrangedfrom 0 5001 0 0", "arrangedfrom 0 1.6 0 361"})
        refused &= Parse(bad, c) == ArrangedFrom && !ArrangedFromOk(c);
    check("...and none that's no place in a room or more than a turn", refused);
    check("...and one at the limits is taken, up and down as well", Parse("arrangedfrom 5000 5000 -5000 360", c) == ArrangedFrom && ArrangedFromOk(c));
    check("steamvrmode with too few numbers is no steamvr list", V("steamvrmode 1 2") == Unknown);
    check("handsetting needs both words (and is no \"hands\" either)", V("handsetting KEY") == Unknown);
    check("hands needs three", V("hands hand controller") == Unknown);
    check("handinput is not hands", V("handinput on") == HandInput);
    check("sub with a word other than off is nothing", V("sub 5 1 on") == Unknown);
    check("universe and up are exact", V("universe ") == Unknown && V("up ") == Unknown && V("debug ") == Unknown);
    check("the pointer's pose (6 numbers) is no panel pose", V("pose 1 2 3 4 5") == Unknown);
    { Cmd t; check("tiles set: the rest after it", Parse("tiles set 2 off", t) == Tiles && t.rest && !std::strcmp(t.rest, "set 2 off")); }
    { Cmd t; check("tiles add: the rest after it", Parse("tiles add 2 off", t) == Tiles && t.rest && !std::strcmp(t.rest, "add 2 off")); }
    { Cmd t; check("tiles pack: the rest after it", Parse("tiles pack", t) == Tiles && t.rest && !std::strcmp(t.rest, "pack")); }
    { Cmd t; check("recentre: the panel and where it is round you", Parse("recentre 101 -33.69", t) == Recentre && t.n == 101 && near(t.yaw, -33.69)); }
    { Cmd t; t.n = 3; check("recentre alone: no panel", Parse("recentre", t) == Recentre && t.n == 0); }
    check("recentre: a panel needs its bearing, a number, and no more", V("recentre 1") == Unknown && V("recentre 0 10") == Unknown &&
          V("recentre 1 nan") == Unknown && V("recentre 1 361") == Unknown && V("recentre 1 10 5") == Unknown && V("recentred") == Unknown);
    { Cmd t; check("tiles recentre: the rest after it", Parse("tiles recentre", t) == Tiles && t.rest && !std::strcmp(t.rest, "recentre")); }
    { Cmd t; check("tiles clear", Parse("tiles clear", t) == Tiles && t.rest && !std::strcmp(t.rest, "clear")); }
    { Cmd t; check("tiles gaps", Parse("tiles gaps", t) == Tiles && t.rest && !std::strcmp(t.rest, "gaps")); }
    { Cmd t; check("tiles centre: the rest after it", Parse("tiles centre 3", t) == Tiles && t.rest && !std::strcmp(t.rest, "centre 3")); }
    { Cmd t; check("tiles centre alone", Parse("tiles centre", t) == Tiles && t.rest && !std::strcmp(t.rest, "centre")); }
    { Cmd t; check("tiles arc: the rest after it", Parse("tiles arc 3", t) == Tiles && t.rest && !std::strcmp(t.rest, "arc 3")); }
    { Cmd t; check("tiles remember: the rest after it", Parse("tiles remember screen:1 tile 0 0 0 1 1.000", t) == Tiles && t.rest && !std::strcmp(t.rest, "remember screen:1 tile 0 0 0 1 1.000")); }
    { Cmd t; check("tiles remember alone", Parse("tiles remember", t) == Tiles && t.rest && !std::strcmp(t.rest, "remember")); }
    check("tiles: not tiles centrex", V("tiles centrex") == Tile);
    { Cmd t; check("tiles alone: no rest", Parse("tiles", t) == Tiles && !t.rest); }
    check("tiles: not a tile key, nor tilesx", V("tilesx") == Tile && V("tiles setx") == Tile);
    check("stay is no state", V("state") == State && V("stay 1") == Unknown);
    { Cmd t; check("floatapp: panel and app", Parse("floatapp 7 org.kde.konsole", t) == FloatApp && t.n == 7 &&
                                                   !std::strcmp(t.appId, "org.kde.konsole") && !t.on); }
    { Cmd t; check("floatapp: asked (floated by the user)", Parse("floatapp 7 org.kde.konsole asked", t) == FloatApp && t.on == 1); }
    { Cmd t; check("floatapp: another word isn't asked", Parse("floatapp 7 org.kde.konsole later", t) == FloatApp && !t.on); }
    { Cmd t; check("barside: panel and edge", Parse("barside 3 right", t) == BarSide && t.n == 3 && !std::strcmp(t.word, "right")); }
    check("barside: an edge is needed", V("barside 3") == Unknown);
    { Cmd t; check("curveset: panel and radius, not curve's", Parse("curveset 2 1.25", t) == CurveSet && t.n == 2 && near(t.w, 1.25)); }
    check("curveset: a radius is needed", V("curveset 2") == Unknown && V("curveset 2 wide") == Unknown);
    { Cmd t; check("sizelock: panel and on or off", Parse("sizelock 3 on", t) == SizeLock && t.n == 3 && !std::strcmp(t.word, "on") &&
                                                       Parse("sizelock 3 off", t) == SizeLock && !std::strcmp(t.word, "off")); }
    check("sizelock: on or off is needed", V("sizelock 3") == Unknown && V("sizelock 3 maybe") == Unknown);
    { Cmd t; check("gamefloat: panel and on or off", Parse("gamefloat 3 on", t) == GameFloat && t.n == 3 && !std::strcmp(t.word, "on")); }
    check("gamefloat: on or off is needed, and it's a panel's", V("gamefloat 3") == Unknown && V("gamefloat 3 maybe") == Unknown &&
          GroupOf(GameFloat) == PanelGroup);
    { Cmd t; check("shortcuts: panel, on, off or none, and a name with its spaces", Parse("shortcuts 5 on Helio Glass", t) == Shortcuts && t.n == 5 &&
                       !std::strcmp(t.word, "on") && !std::strcmp(t.rest, "Helio Glass") &&
                       Parse("shortcuts 5 none", t) == Shortcuts && !std::strcmp(t.word, "none") && !*t.rest); }
    check("shortcuts: the answer only, and a panel's", V("shortcuts 5") == Unknown && V("shortcuts 5 ask") == Unknown && GroupOf(Shortcuts) == PanelGroup);
    check("groups: a hand-set curve and the size lock are panels'", GroupOf(CurveSet) == PanelGroup && GroupOf(SizeLock) == PanelGroup);
    check("groups: tiles", GroupOf(Anchor) == TileGroup && GroupOf(Tiles) == TileGroup && GroupOf(FloatApp) == TileGroup);

    // Which handler runs each verb (ft_vr_command's dispatch): every verb has one, Unknown none.
    bool grouped = true;
    for (int v = Place; v <= kLastVerb; ++v)
        if (GroupOf(Verb(v)) == NoGroup) grouped = false, std::printf("      verb %d has no group\n", v);
    check("every verb has a handler group", grouped);
    check("unknown has none", GroupOf(Unknown) == NoGroup);
    check("groups: panels, readouts, visibility",
          GroupOf(Pin) == PanelGroup && GroupOf(Front) == PanelGroup && GroupOf(Get) == PanelGroup &&
              GroupOf(Screens) == ReadoutGroup && GroupOf(State) == ReadoutGroup && GroupOf(Pause) == VisibilityGroup &&
              GroupOf(Controllers) == VisibilityGroup);
    check("groups: helper words, hand features, cutouts, floating, spin",
          GroupOf(Hands) == HelperWordGroup && GroupOf(SpinDistance) == HelperWordGroup &&
              GroupOf(GrabThat) == HandFeatureGroup && GroupOf(Cutouts) == CutoutsGroup && GroupOf(Up) == FloatGroup &&
              GroupOf(Moving) == FloatGroup && GroupOf(Spin) == SpinGroup && GroupOf(Shift) == SpinGroup && GroupOf(ShiftBack) == SpinGroup && GroupOf(Recentre) == SpinGroup);
    return failed ? 1 : 0;
}
