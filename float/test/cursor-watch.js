// cursor-watch-test.py's KWin: what frametop-float.js reports of the cursor while ft-screens has the mouse locked.
const fs = require("fs"), vm = require("vm"), path = require("path");
const SCRIPT = path.join(__dirname, "..", "frametop-float.js");
let failed = 0;
function check(what, got, want) {
    const ok = JSON.stringify(got) === JSON.stringify(want);
    failed += !ok;
    console.log((ok ? "ok    " : "FAIL  ") + what + (ok ? "" : ": got " + JSON.stringify(got) + ", want " + JSON.stringify(want)));
}
class Signal {
    constructor() { this.slots = []; }
    connect(f) { this.slots.push(f); }
    disconnect(f) { this.slots = this.slots.filter(s => s !== f); }
    emit(...a) { this.slots.slice().forEach(f => f(...a)); }
}
const timers = [], sent = [], any = new Signal();
let command;
class QTimer {
    constructor() { this.timeout = new Signal(); this.on = false; timers.push(this); }
    start() { this.on = true; }
    stop() { this.on = false; }
}
const screen = {name: "WL-0", geometry: {x: 0, y: 0, width: 2000, height: 1000}};
const spare = {name: "WL-1", geometry: {x: 4000, y: 4000, width: 1000, height: 1000}};
function win(id, output, x, y, width, height, more) {
    const w = {internalId: id, managed: true, normalWindow: true, output, frameGeometry: {x, y, width, height}, clientGeometry: {x, y, width, height}};
    ["frameGeometryChanged", "outputChanged", "keepBelowChanged", "interactiveMoveResizeStarted", "interactiveMoveResizeFinished",
     "fullScreenChanged", "minimizedChanged", "maximizedChanged", "tileChanged"].forEach(n => { w[n] = new Signal(); });
    return Object.assign(w, more);
}
const game = win("game", screen, 196, 70, 1008, 534, {clientGeometry: {x: 200, y: 100, width: 1000, height: 500}});
const floating = win("float", spare, 4100, 4100, 800, 600, {clientGeometry: {x: 4100, y: 4130, width: 800, height: 570}});
const workspace = {windows: [game, floating], cursorPos: {x: 300, y: 200}, cursorPosChanged: new Signal(), screens: [screen, spare],
                   screensChanged: any, windowAdded: any, windowRemoved: any, windowActivated: any, clientArea: () => screen.geometry,
                   windowList() { return this.windows; }, get stackingOrder() { return this.windows; }};
vm.runInContext(fs.readFileSync(SCRIPT, "utf8"), vm.createContext({
    workspace, KWin: {MaximizeArea: 2}, QTimer, Date, print() {}, registerUserActionsMenu() {},
    callDBus: (s, p, i, method, arg) => { if (method === "Event") sent.push(JSON.parse(arg)); else command = arg; }}));
const say = c => { sent.length = 0; command(JSON.stringify([c])); };
const cursor = () => sent.filter(e => e.ev === "cursor");
const tick = n => { sent.length = 0; for (; n; --n) timers.filter(t => t.on && t.interval === 50).forEach(t => t.timeout.emit()); return cursor(); };
say({cmd: "config", screens: 1});
check("not asked: the cursor isn't listened to", workspace.cursorPosChanged.slots.length, 0);

const part = [0.1, 0.1, 0.6, 0.6];
say({cmd: "cursor-watch", output: "WL-0"});
check("asked: answers at once, with the part of its screen the window's content has", cursor(), [{ev: "cursor", moved: false, win: part}]);
check("no move: nothing for a second", tick(19), []);
check("...then that it's still there", tick(1), [{ev: "cursor", moved: false, win: part}]);
for (let i = 0; i < 30; ++i) workspace.cursorPosChanged.emit();
check("moves: one report a tick", tick(3), [{ev: "cursor", moved: true, win: part}]);
workspace.windows.push(win("menu", screen, 1100, 300, 300, 500, {popupWindow: true, transientFor: game}));
check("its menu hanging out of it counts", tick(20)[0].win, [0.1, 0.1, 0.7, 0.8]);
workspace.windows.pop();
game.output = spare;
check("moved to another output: gone, once", tick(60), [{ev: "cursor", moved: false, gone: true}]);
check("...and no longer listened to", workspace.cursorPosChanged.slots.length, 0);
game.output = screen;

workspace.cursorPos = {x: 1900, y: 900};
say({cmd: "cursor-watch", output: "WL-0"});
check("over no window: the whole screen", cursor(), [{ev: "cursor", moved: false}]);
workspace.cursorPos = {x: 4300, y: 4300};
say({cmd: "cursor-watch", output: "WL-1"});
workspace.windows.push(win("dialog", spare, 4000, 4000, 1000, 1000, {popupWindow: true, transientFor: floating}));
workspace.cursorPos = {x: 4050, y: 4050};
say({cmd: "cursor-watch", output: "WL-1"});
check("a floating window: its content, without its menu", cursor(), [{ev: "cursor", moved: false, win: [0.1, 0.13, 0.9, 0.7]}]);
workspace.windows.pop();
check("asked twice: one listener", workspace.cursorPosChanged.slots.length, 1);
workspace.cursorPos = {x: 300, y: 200};
say({cmd: "cursor-watch", output: "WL-1"});
check("a floating window with the cursor still on another screen: its content", cursor(), [{ev: "cursor", moved: false, win: [0.1, 0.13, 0.9, 0.7]}]);
workspace.cursorPos = {x: 4300, y: 4300};
say({cmd: "cursor-watch", output: "WL-0"});
check("a desktop screen with the cursor still on another: no window yet", cursor(), [{ev: "cursor", moved: false}]);
workspace.cursorPos = {x: 300, y: 200};
workspace.cursorPosChanged.emit();
check("...then the one it comes to", tick(1), [{ev: "cursor", moved: true, win: part}]);
workspace.cursorPos = {x: 1900, y: 900};
say({cmd: "cursor-watch", output: "WL-0"});
workspace.cursorPos = {x: 300, y: 200};
workspace.cursorPosChanged.emit();
check("locked over no window: still the whole screen when it crosses one", tick(1), [{ev: "cursor", moved: true}]);
say({cmd: "cursor-watch", output: null});
check("told to stop: silent, not listening", [tick(40), workspace.cursorPosChanged.slots.length], [[], 0]);
process.exit(failed ? 1 : 0);
