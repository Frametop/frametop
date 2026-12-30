// frametop-float: the KWin side of floating windows (see docs/floating-windows.md). ft-floatd
// loads it into the desktop's KWin over D-Bus (org.kde.kwin.Scripting) and talks to it:
//   - events go to ft-floatd as JSON strings (org.frametop.Float.Event), for the windows it
//     cares about: floating windows (the ones on a spare output, WL-<screens> and up), their
//     popups and dialogs, new windows, and requests to float or dock one;
//   - commands come back through a long poll: the script calls NextCommand, ft-floatd
//     answers when it has one (or after a while with nothing), and the script calls again.
// KWin scripts can call D-Bus but can't serve it, hence the poll. Window ids are KWin's
// internalId (a UUID string).

const SERVICE = "org.frametop.Float", PATH = "/Float", IFACE = "org.frametop.Float";
let screens = 0;       // outputs WL-0 .. WL-<screens - 1> are screens; the rest are spares
let polling = false;
const watched = {};    // id -> true once its signals are connected
let marking = false;   // the script itself is setting keep-below (see mark)
const settled = {};    // id -> {output, frame, fullScreen, maximized}: where a window belongs (see putBack)
const held = {};       // id -> {w, h, until, asked}: a size asked for, for a second (see hold)
const moved = {};      // id -> true, or "back" once put back: it moved while KWin changed the outputs
const late = {};       // id -> true: its size (or place) on a spare came in, to take next turn (see asItWas)
let layout = "", layoutOutputs = {}, layoutSince = 0;  // the outputs at the last screensChanged
const activeAt = {};   // id -> when it was last KWin's active window (ms), for frunner's most recent

function send(ev) {
    callDBus(SERVICE, PATH, IFACE, "Event", JSON.stringify(ev));
}

function outputIndex(o) {
    const m = o ? /^WL-(\d+)$/.exec(o.name) : null;
    return m ? parseInt(m[1]) : -1;
}
function isSpare(o) {
    return screens > 0 && outputIndex(o) >= screens;
}
function rect(g) {
    return {x: g.x, y: g.y, w: g.width, h: g.height};
}
function byId(id) {
    const all = workspace.windowList();
    for (let i = 0; i < all.length; ++i)
        if (String(all[i].internalId) === id) return all[i];
    return null;
}
function outputByName(name) {
    const all = workspace.screens;
    for (let i = 0; i < all.length; ++i)
        if (all[i].name === name) return all[i];
    return null;
}
function info(w) {
    const o = w.output;
    return {
        id: String(w.internalId), pid: w.pid, cls: String(w.resourceClass), app: String(w.desktopFileName),
        caption: String(w.caption), output: o ? o.name : "", outputRect: o ? rect(o.geometry) : null,
        // (kscreen-doctor shows 1 for every output from KWin 6.6; its outputs have devicePixelRatio, not scale)
        outputScale: o ? (o.devicePixelRatio || o.scale || 0) : 0,
        frame: rect(w.frameGeometry), client: rect(w.clientGeometry), popup: w.popupWindow,
        transient: w.transient, parent: w.transientFor ? String(w.transientFor.internalId) : "",
        normal: w.normalWindow, dialog: w.dialog, fullScreen: w.fullScreen, minimized: w.minimized,
        onAllDesktops: w.onAllDesktops, maximized: isMaximized(w), activeAt: activeAt[String(w.internalId)] || 0
    };
}

// KWin 6.2's scripts have no maximize mode to read: a window is maximized when it fills its
// output's maximize area.
function isMaximized(w) {
    if (!w.normalWindow || !w.output) return false;
    const a = workspace.clientArea(KWin.MaximizeArea, w), g = w.frameGeometry;
    return g.x === a.x && g.y === a.y && g.width === a.width && g.height === a.height;
}

// As maximized, one way or both: a floating window's output is bigger than it both ways. (Within a pixel:
// the area can be fractional, the window's size is whole.)
function fills(w) {
    const a = workspace.clientArea(KWin.MaximizeArea, w), g = w.frameGeometry;
    return Math.abs(g.width - a.width) < 1 || Math.abs(g.height - a.height) < 1;
}

function report(type, w) {
    if (w.deleted) return;  // a window on its way out still changes output and size
    const ev = info(w);
    ev.ev = type;
    send(ev);
}

// KWin's placement memory (its PlacementTracker) keeps each window's geometry for each layout of
// the outputs (every enabled output's name and geometry), and when the outputs come back to a
// layout it has seen, it puts the windows back where they were in it. That's for plugging monitors
// in and out, and it does harm here. A spare output changes size after its window does, so what
// KWin keeps for a spare's size is the window's next size: resizing a floating window back to a
// size it had set off an endless flip between two sizes. And floating or docking one window could
// move others, even onto a spare or off one. So the script keeps where each window belongs
// (settled), tells ft-floatd nothing while KWin changes the outputs, and once KWin is done
// (screensChanged comes after its restore) puts the floating windows back, and the screens' windows
// too when only spares changed.
function outputsNow() {
    const all = workspace.screens, out = {};
    for (let i = 0; i < all.length; ++i) {
        const g = all[i].geometry;
        out[all[i].name] = g.x + "," + g.y + " " + g.width + "x" + g.height;
    }
    return out;
}
function keyOf(outputs) {
    return Object.keys(outputs).sort().map(n => n + "=" + outputs[n]).join(" ");
}
function takeLayout() {
    layoutOutputs = outputsNow();
    layout = keyOf(layoutOutputs);
    layoutSince = 0;
}
// KWin is changing the outputs: they differ from the last screensChanged.
function changingOutputs() {
    if (keyOf(outputsNow()) === layout) {
        layoutSince = 0;
        return false;
    }
    if (!layoutSince) {
        layoutSince = Date.now();
    } else if (Date.now() - layoutSince > 2000) {
        takeLayout();  // screensChanged should have come by now: don't stay quiet for good
        return false;
    }
    return true;
}
function settle(w) {
    if (w.output) {
        settled[String(w.internalId)] = {output: w.output.name, frame: rect(w.frameGeometry), fullScreen: w.fullScreen};
    }
}
// ft-floatd put the window here: it's where it belongs now.
function expect(w, output, c, fullScreen) {
    settled[String(w.internalId)] = {output: output, frame: {x: c.x, y: c.y, w: c.w, h: c.h}, fullScreen: fullScreen};
    hold(w, c.w, c.h);
}

// A size asked for (by ft-floatd, or by the script putting a window back) comes in when the app
// answers, and until then the app can still answer older requests: one KWin's restore made, or,
// just after it opened, its own. For a second, the script asks again instead of taking those;
// then it takes the size the window has (an app can refuse a size, below its minimum).
const holdTimer = new QTimer();
holdTimer.singleShot = true;
holdTimer.timeout.connect(() => {
    const now = Date.now();
    Object.keys(held).forEach(id => {
        const h = held[id];
        if (h.until > now) return;
        delete held[id];
        const w = byId(id);
        if (!h.asked || !w || w.deleted) return;  // (nothing held back: nothing to tell)
        settle(w);
        if (isSpare(w.output)) report("geometry", w);
    });
    if (Object.keys(held).length) holdTimer.start();
});
function hold(w, width, height) {
    held[String(w.internalId)] = {w: width, h: height, until: Date.now() + 1000};
    holdTimer.interval = 1100;
    holdTimer.start();
}
// (ft-floatd's sizes can be fractional, the window's are whole: within a pixel is the same.)
function sized(w, width, height) {
    const g = w.frameGeometry;
    return Math.abs(g.width - width) < 1 && Math.abs(g.height - height) < 1;
}
// A size change while a size is held: true when it isn't that size (the script asked again).
function holding(w) {
    const id = String(w.internalId), h = held[id], s = settled[id];
    if (!h) return false;
    if (!s || h.until < Date.now() || w.move || w.resize || sized(w, h.w, h.h)) {
        delete held[id];
        return false;
    }
    w.frameGeometry = {x: s.frame.x, y: s.frame.y, width: h.w, height: h.h};
    h.asked = true;
    return true;
}

// A floating window stays an ordinary window, whatever KWin's snap keys (Meta+arrow), its tiles and
// maximizing make of it: its output is its size plus a margin, so half of it (or all of it) is no size to
// take, and the next press would halve it (or grow it) again. Its size comes in before KWin says it's
// maximized, and in KWin 6.2 before it's in a tile, so a size on a spare is taken a turn of KWin's event
// loop later (lateTimer), and when one of these came with it, it's asked for as it was instead.
function asItWas(w) {
    const id = String(w.internalId), s = settled[id];
    if (!s || !w.output || s.output !== w.output.name || s.fullScreen) return;
    if (!sized(w, s.frame.w, s.frame.h)) delete late[id];  // (at its size already: ft-floatd may wait for it)
    hold(w, s.frame.w, s.frame.h);
    w.frameGeometry = {x: s.frame.x, y: s.frame.y, width: s.frame.w, height: s.frame.h};
}
// True when it was in a tile.
function untile(w) {
    if (!isSpare(w.output) || !w.normalWindow || !w.tile) return false;
    w.tile = null;
    asItWas(w);
    return true;
}
const lateTimer = new QTimer();
lateTimer.singleShot = true;
lateTimer.interval = 0;
lateTimer.timeout.connect(() => {
    Object.keys(late).forEach(id => {
        delete late[id];
        const w = byId(id), s = settled[id];
        if (!w || w.deleted) return;
        if (changingOutputs()) {
            moved[id] = true;
            return;
        }
        if (s && s.fullScreen !== w.fullScreen) delete held[id];  // (full screen's size, or the one after it)
        if (untile(w) ? !(s && sized(w, s.frame.w, s.frame.h)) : holding(w)) return;
        settle(w);
        if (isSpare(w.output)) report("geometry", w);
    });
});

// Runs while KWin's output change still counts as going on (nothing reported), so the steps on
// the way don't reach ft-floatd: told only where the window ends up (see reportMoved).
function putBack(w, screensChanged) {
    const id = String(w.internalId), s = settled[id];
    if (w.deleted || !s || screens === 0 || !marked(w)) return;
    const o = outputByName(s.output);
    // KWin's restore sets full screen (and maximized) as it was in that layout too: with a
    // floating window that flipped forever, its output changing size with it. Ask for the
    // state it had: KWin's request hasn't reached the app yet, so it never sees it.
    w.fullScreen = s.fullScreen;
    if (o && isSpare(o) && !s.fullScreen) {
        w.setMaximize(false, false);
        if (w.tile) w.tile = null;
    }
    // Not where KWin had to move it: its output went, a screen changed, or it's full screen or
    // maximized (KWin fits those to their output).
    const back = o && !s.fullScreen && !w.fullScreen && !w.move && !w.resize && !s.maximized
        && (isSpare(o) || (!screensChanged && !isMaximized(w)));
    if (!back) return;
    if (!w.output || w.output.name !== s.output) workspace.sendClientToScreen(w, o);
    w.frameGeometry = {x: s.frame.x, y: s.frame.y, width: s.frame.w, height: s.frame.h};
    if (isSpare(o)) hold(w, s.frame.w, s.frame.h);
    // Moved during the change (by KWin, by the lines above, or the size ft-floatd asked for came
    // in): report where it is, and keep settled as it is.
    if (moved[id]) moved[id] = "back";
}
// After an output change: tell ft-floatd where the windows that moved during it are now.
function reportMoved(w) {
    const id = String(w.internalId), s = settled[id], how = moved[id];
    if (!how) return;
    delete moved[id];
    if (w.deleted) return;
    if (how !== "back") settle(w);
    if (!w.output || !s || w.output.name !== s.output) {
        report("output", w);
        mark(w);
    } else if (isSpare(w.output)) {
        report("geometry", w);
    }
}
workspace.screensChanged.connect(() => {
    const before = layoutOutputs, now = outputsNow();
    if (keyOf(now) === layout) return;
    let screensChanged = screens === 0;
    Object.keys(Object.assign({}, before, now)).forEach(name => {
        const m = /^WL-(\d+)$/.exec(name);
        if (before[name] !== now[name] && !(m && parseInt(m[1]) >= screens)) screensChanged = true;
    });
    const all = workspace.windowList();
    all.forEach(w => {  // (a size the app took just before it all: not one to undo)
        const id = String(w.internalId);
        if (late[id] && !moved[id] && !held[id] && !w.tile) settle(w);
    });
    all.forEach(w => putBack(w, screensChanged));
    takeLayout();
    all.forEach(reportMoved);
});

// Floating windows, and popups and dialogs on a spare output: tell ft-floatd about changes.
function watch(w) {
    const id = String(w.internalId);
    if (watched[id]) return;
    watched[id] = true;
    const onSpare = () => isSpare(w.output);
    w.frameGeometryChanged.connect(() => {
        if (changingOutputs()) {
            moved[id] = true;
            return;
        }
        if (onSpare()) {
            late[id] = true;
            lateTimer.start();
        } else if (!holding(w)) {
            settle(w);
        }
    });
    w.outputChanged.connect(() => {
        if (changingOutputs()) {
            moved[id] = true;
            return;
        }
        if (!held[id]) settle(w);  // (held: the place asked for is settled already)
        report("output", w);
        mark(w);
    });
    w.keepBelowChanged.connect(() => keepBelowChanged(w));
    // A window on the screens moved by its title bar (user, 2026-10-30): ft-screens may tear it off
    // into a floating window then (a pull on the wheel).
    const onScreens = () => screens > 0 && w.normalWindow && !w.popupWindow && !onSpare();
    w.interactiveMoveResizeStarted.connect(() => {
        if (onSpare()) send({ev: "move-start", id: id, move: w.move, resize: w.resize, frame: rect(w.frameGeometry)});
        else if (onScreens() && w.move) send({ev: "screen-move", id: id, moving: true});
    });
    w.interactiveMoveResizeFinished.connect(() => {
        if (onSpare()) report("move-end", w);
        else if (onScreens()) send({ev: "screen-move", id: id, moving: false});
    });
    w.fullScreenChanged.connect(() => {
        if (changingOutputs()) {
            moved[id] = true;
            return;
        }
        if (settled[id]) settled[id].fullScreen = w.fullScreen;
        delete held[id];  // (a size asked for before it)
        if (onSpare()) report("fullscreen", w);
    });
    w.minimizedChanged.connect(() => { if (onSpare()) report("minimized", w); });
    w.maximizedChanged.connect(() => {
        if (!onSpare() || !w.normalWindow || w.fullScreen) return;
        w.setMaximize(false, false);
        // (not on its way back: that size is the app's answer. KWin 6.2 doesn't say which it is.)
        const maximized = w.maximizeMode === undefined ? fills(w) : w.maximizeMode !== 0;
        if (maximized && !changingOutputs()) asItWas(w);
    });
    if (w.tileChanged) w.tileChanged.connect(() => { if (!changingOutputs()) untile(w); });
}

workspace.windowAdded.connect(w => {
    watch(w);
    settle(w);
    report("added", w);
});
workspace.windowRemoved.connect(w => {
    const id = String(w.internalId);
    send({ev: "removed", id: id});
    delete watched[id];
    delete settled[id];
    delete held[id];
    delete late[id];
    delete moved[id];
    delete activeAt[id];
});
workspace.windowActivated.connect(w => {
    if (!w) send({ev: "inactive"});   // (no window has the keyboard: ft_appkeys.py)
    if (w) activeAt[String(w.internalId)] = Date.now();
    if (w) report("activated", w);   // (any window: a password prompt goes over a floating one only if it was active)
});
takeLayout();
workspace.windowList().forEach(w => {
    watch(w);
    settle(w);
});
if (workspace.activeWindow) {   // (ft-floatd just started: which window is active, before any is activated again)
    activeAt[String(workspace.activeWindow.internalId)] = Date.now();
    report("activated", workspace.activeWindow);
}

// Keep-below means "floating" in the Frametop desktop. The title bar's float button (Frametop's
// window decoration, decoration/) is the Keep Below button, so setting the flag on a window on
// the screens floats it, and clearing it on a floating one docks it. The script keeps the flag
// set on every floating window, its dialogs included, and cleared everywhere else, however the
// window got there. Kept below, a window alone on its own output only has the wallpaper under it.
function marked(w) {
    return w.managed && !w.deleted && !w.specialWindow && !w.popupWindow;
}
function topOf(w) {
    let top = w;
    for (let n = 0; top.transientFor && n < 10; ++n) top = top.transientFor;
    return top;
}
function mark(w) {
    if (screens === 0 || !marked(w)) return;
    const want = isSpare(w.output);
    if (w.keepBelow === want) return;
    marking = true;
    w.keepBelow = want;
    marking = false;
}
function keepBelowChanged(w) {
    if (marking || screens === 0 || !marked(w)) return;
    const top = topOf(w);
    if (w.keepBelow !== isSpare(top.output)) requestFloat(top);
}

function requestFloat(w) {
    if (!w || !w.normalWindow || w.popupWindow) return;
    report(isSpare(w.output) ? "dock-request" : "float-request", w);
}

registerUserActionsMenu(w => {
    if (!w.normalWindow || w.popupWindow) return null;
    const floating = isSpare(w.output);
    return {
        text: floating ? "Back to Desktop" : "Float in VR",
        icon: floating ? "window-restore" : "window-new",
        triggered: () => requestFloat(w)
    };
});
// The float key is the input relay's (float_toggle, Meta+Shift+F by default): it reaches us as
// "request-pointer". No shortcut of KWin's own, so one press can't float a window and dock it again.

// The window under KWin's pointer (where the 3D mouse or a laser last was on a panel): the top
// one there, a popup or dialog standing for the window it belongs to. Null over the wallpaper
// or the taskbar.
function underPointer() {
    const p = workspace.cursorPos;
    const order = workspace.stackingOrder;
    for (let i = order.length - 1; i >= 0; --i) {
        const w = order[i];
        if (w.deleted || w.minimized || w.hidden || !w.managed) continue;
        const g = w.frameGeometry;
        if (p.x < g.x || p.y < g.y || p.x >= g.x + g.width || p.y >= g.y + g.height) continue;
        const top = topOf(w);
        return top.normalWindow && !top.popupWindow ? top : null;
    }
    return null;
}

// ft-screens' mouse lock (screens/vrmouselock.cpp): while it lasts, whether KWin's cursor moved (it stays put
// while a game holds the pointer) and where the locked window is on its screen, at most every 50 ms and at least
// once a second. The window is the floating one the panel shows, or on a desktop screen the one under the pointer when
// it starts, or there's none to say. KWin's cursor gets to a panel only with the first motion there, so if it starts
// elsewhere (locked by the key with the mouse at rest), that's when it's looked for. Its content only: a game that
// scrolls its map at the edge gets nothing on the title bar or a border, where a click resizes it. Its dialogs and
// menus count as part of it, but for a floating window's, which have panels of their own.
let cursorOutput = "", cursorWindow = null, cursorSeen = false, cursorMoved = false, cursorTicks = 0;
const cursorTimer = new QTimer();
cursorTimer.interval = 50;
cursorTimer.timeout.connect(() => {
    if (cursorMoved || ++cursorTicks >= 20) cursorReport();
});
function cursorFind() {
    const o = outputByName(cursorOutput), s = o && o.geometry, p = workspace.cursorPos;
    if (cursorSeen || !s) return;
    if (isSpare(o)) {
        cursorWindow = workspace.windowList().find(w => w.output && w.output.name === cursorOutput && w.managed && w.normalWindow &&
            !w.popupWindow && !w.deleted && !w.minimized && !w.hidden && topOf(w) === w) || null;
        cursorSeen = !!cursorWindow;
        return;
    }
    if (p.x < s.x || p.y < s.y || p.x >= s.x + s.width || p.y >= s.y + s.height) return;
    cursorSeen = true;
    const w = underPointer();
    if (w && w.output && w.output.name === cursorOutput) cursorWindow = w;
}
function cursorReport() {
    cursorFind();
    const ev = {ev: "cursor", moved: cursorMoved};
    cursorMoved = false;
    cursorTicks = 0;
    if (cursorWindow) {
        const w = cursorWindow, o = outputByName(cursorOutput);
        if (w.deleted || w.minimized || !o || !w.output || w.output.name !== cursorOutput) {
            ev.gone = true;
        } else {
            const c = w.clientGeometry;
            let l = c.x, t = c.y, r = l + c.width, b = t + c.height;
            if (!isSpare(w.output)) workspace.windowList().forEach(x => {
                if (x === w || x.deleted || x.minimized || x.hidden || topOf(x) !== w) return;
                const g = x.frameGeometry;
                l = Math.min(l, g.x), t = Math.min(t, g.y), r = Math.max(r, g.x + g.width), b = Math.max(b, g.y + g.height);
            });
            const s = o.geometry, part = (v, from, size) => Math.min(1, Math.max(0, (v - from) / size));
            ev.win = [part(l, s.x, s.width), part(t, s.y, s.height), part(r, s.x, s.width), part(b, s.y, s.height)];
        }
    }
    send(ev);
    if (ev.gone) cursorWatch(null);
}
function cursorMove() {
    cursorMoved = true;
}
function cursorWatch(output) {
    if (cursorOutput) workspace.cursorPosChanged.disconnect(cursorMove);  // (heard only while asked: every mouse move)
    cursorTimer.stop();
    cursorOutput = output || "";
    cursorWindow = null;
    cursorSeen = false;
    if (!output) return;
    cursorMoved = false;
    workspace.cursorPosChanged.connect(cursorMove);
    cursorReport();
    if (cursorOutput) cursorTimer.start();
}
function run(c) {
    const w = c.id ? byId(c.id) : null;
    switch (c.cmd) {
        case "config":
            screens = c.screens;
            workspace.windowList().forEach(w => { report("window", w); mark(w); });
            break;
        case "mark":  // after a float that didn't happen: keep-below back as it was
            if (w) mark(w);
            break;
        case "place": {  // onto an output, at a frame rectangle (logical, global)
            if (!w) break;
            const o = outputByName(c.output);
            if (!o) break;
            if (w.fullScreen && !c.keepFullScreen) w.fullScreen = false;
            w.setMaximize(false, false);
            if (w.tile) w.tile = null;  // (half a screen: not half of its own output)
            expect(w, o.name, c, w.fullScreen && !!c.keepFullScreen);
            workspace.sendClientToScreen(w, o);
            w.frameGeometry = {x: c.x, y: c.y, width: c.w, height: c.h};
            if (c.onAllDesktops !== undefined) w.onAllDesktops = c.onAllDesktops;
            if (c.maximized) {
                // Maximized: KWin picks the size, and the place above is only where it goes.
                delete held[c.id];
                settled[c.id].maximized = true;
                w.setMaximize(true, true);
            }
            break;
        }
        case "geometry":
            if (!w) break;
            expect(w, settled[c.id] ? settled[c.id].output : (w.output ? w.output.name : ""), c, w.fullScreen);
            w.frameGeometry = {x: c.x, y: c.y, width: c.w, height: c.h};
            break;
        case "close":
            if (w) w.closeWindow();
            break;
        case "close-active": {  // the close key: as KWin's own Alt+F4, which a window can hold back
            const a = workspace.activeWindow;
            if (a && !a.desktopWindow && !a.dock) a.closeWindow();
            break;
        }
        case "activate":
            if (w && w.minimized) w.minimized = false;
            if (w) workspace.activeWindow = w;
            break;
        case "to-output": {  // a launched window that opens docked, onto that screen (frunner)
            const o = outputByName(c.output);
            if (w && o && (!w.output || w.output.name !== o.name)) workspace.sendClientToScreen(w, o);
            if (w) workspace.activeWindow = w;
            break;
        }
        case "activate-output": {  // the top window on that output (a spin brought it to the front)
            const order = workspace.stackingOrder;
            for (let i = order.length - 1; i >= 0; --i) {
                const o = order[i];
                if (o.deleted || o.minimized || o.hidden || !o.managed || !o.output) continue;
                if (o.output.name !== c.output || !o.normalWindow || o.popupWindow) continue;
                workspace.activeWindow = o;
                break;
            }
            break;
        }
        case "minimize":
            if (w) w.minimized = c.on;
            break;
        case "info":
            if (w) report("window", w);
            break;
        case "report-all":  // a profile's capture: every window as it is now, then a marker
            workspace.windowList().forEach(w => report("window", w));
            send({ev: "reported", token: c.token});
            break;
        case "request-float":  // ft-float float ID: float it, if it isn't floating
            if (w && !isSpare(w.output)) requestFloat(w);
            break;
        case "request-active":  // ft-float float|dock active
            requestFloat(workspace.activeWindow);
            break;
        case "cursor-watch":  // OUTPUT, or nothing to stop
            cursorWatch(c.output);
            break;
        case "request-pointer":  // the float key: the window under the pointer, else the active one
            requestFloat(underPointer() || workspace.activeWindow);
            break;
    }
}

// The long poll has one failure mode: a reply that never comes. KWin's callDBus never calls
// back when a call fails (an error reply, ft-floatd gone, or its 25 s D-Bus timeout, which
// ft-floatd blocked that long hits); it only logs "Received D-Bus message is error". Then
// polling stays true and the script stops hearing commands until KWin reloads it. A watchdog
// re-arms the poll. Its period must stay above that 25 s timeout, whatever ft-floatd's
// POLL_SECONDS is: by then the call it gives up on has ended. The serial is for a reply that
// still comes later (KWin stalled with the reply queued): it runs its commands (ft-floatd
// sends each one once) but doesn't poll again. Two polls would answer each other for good,
// since ft-floatd answers a waiting poll empty when the next one comes.
// When the watchdog fires again and again, ft-floatd is gone, and only starting it again
// helps (it reloads the script then). Each failed call is a line in KWin's log, so the
// script says so once and waits twice as long each time, up to 5 minutes. A reply starts
// over at 30 s, so a lost reply is still polled again after 30 s.
const POLL_WAIT = 30000, POLL_WAIT_MAX = 300000;
const pollWatchdog = new QTimer();
pollWatchdog.singleShot = true;
pollWatchdog.interval = POLL_WAIT;
let pollLost = false;  // the watchdog fired, and no reply since
pollWatchdog.timeout.connect(() => {
    if (!pollLost) print("frametop-float: NextCommand didn't answer, polling again");
    pollLost = true;
    pollWatchdog.interval = Math.min(pollWatchdog.interval * 2, POLL_WAIT_MAX);
    polling = false;
    poll();
});
let pollSerial = 0;

function poll() {
    if (polling) return;
    polling = true;
    const serial = ++pollSerial;
    pollWatchdog.start();
    callDBus(SERVICE, PATH, IFACE, "NextCommand", reply => {
        const current = serial === pollSerial;  // not a call the watchdog gave up on
        if (current) {
            pollWatchdog.stop();
            pollWatchdog.interval = POLL_WAIT;
            pollLost = false;
            polling = false;
        }
        if (reply) {
            try {
                JSON.parse(reply).forEach(run);
            } catch (e) {
                print("frametop-float: bad command " + reply + ": " + e);
            }
        }
        if (current) poll();
    });
}

send({ev: "hello"});
poll();
