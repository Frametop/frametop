// steamhook.js in a fake Steam window, under node (test_steamhook.py runs it):
//   node keyboard/test/steamhook-test.js keyboard/host/steamhook.js
// Steam's parts are stand-ins with the names the hook reaches for: SteamUIStore's windows and
// their VirtualKeyboardManager (its show on the prototype, as Steam's is, and whether it's up
// in m_bIsVirtualKeyboardShowing), and each window's document for the user's presses and the
// focused element.
"use strict";
const fs = require("fs");
const assert = require("assert");
const install = eval(fs.readFileSync(process.argv[2], "utf8"));

let clock = 0, failures = 0;
const timers = [];
function check(what, fn) {
    try { fn(); console.log(`ok    ${what}`); }
    catch (e) { failures++; console.log(`FAIL  ${what}: ${e.message}`); }
}

function makeDoc() {
    return {
        activeElement: null,
        listeners: {},
        addEventListener(kind, fn) { (this.listeners[kind] ||= []).push(fn); },
        removeEventListener(kind, fn) { this.listeners[kind] = (this.listeners[kind] || []).filter(f => f !== fn); },
        fire(kind) { for (const fn of [...(this.listeners[kind] || [])]) fn(); },
        count() { return Object.values(this.listeners).reduce((n, list) => n + list.length, 0); },
    };
}
class Manager {
    constructor(key, doc) {
        this.m_Instance = {GetVROverlayKey: () => key};
        this.m_ownerWindow = {document: doc};
        this.m_bIsVirtualKeyboardShowing = {Value: false};
        this.calls = [];
    }
    SetVirtualKeyboardShownInternal(open) { this.calls.push(open); this.m_bIsVirtualKeyboardShowing.Value = open; }
    take() { return this.calls.splice(0); }
}
const root = {
    performance: {now: () => clock},
    setInterval: fn => { timers.push(fn); return timers.length; },
    clearInterval: () => {},
    SteamUIStore: {WindowStore: {SteamUIWindows: []}},
};
const doc = makeDoc(), main = new Manager("valve.steam.gamepadui.main", doc);
const otherDoc = makeDoc(), other = new Manager("valve.steam.gamepadui.keyboard", otherDoc);
root.SteamUIStore.WindowStore.SteamUIWindows.push({VirtualKeyboardManager: main}, {VirtualKeyboardManager: other});
const api = () => root.__frametopKeyboardV1;
const poll = shut => { clock += 100; return api().poll(shut); };

const NONE = {kept: 0, ask: false, done: false, button: false};
const field = () => ({tagName: "INPUT"});

check("it goes in, and only into Steam's own windows", () => {
    assert.strictEqual(install(root, 1500), true);
    assert.deepStrictEqual(poll(false), NONE);
    assert.ok(Object.prototype.hasOwnProperty.call(main, "SetVirtualKeyboardShownInternal"));
    assert.ok(!Object.prototype.hasOwnProperty.call(other, "SetVirtualKeyboardShownInternal"));
    assert.strictEqual(otherDoc.count(), 0);
});

check("while Frametop's keyboard isn't in service, Steam's is its own", () => {
    doc.activeElement = field();
    main.SetVirtualKeyboardShownInternal(true);
    main.SetVirtualKeyboardShownInternal(false);
    assert.deepStrictEqual(main.take(), [true, false]);
    assert.deepStrictEqual(poll(false), NONE);
});

check("a keyboard of Steam's that's up as Frametop's comes into service is closed, once", () => {
    main.SetVirtualKeyboardShownInternal(true);
    main.take();
    assert.deepStrictEqual(poll(true), {kept: 1, ask: false, done: false, button: false});
    assert.deepStrictEqual(main.take(), [false]);
    assert.deepStrictEqual(poll(true), NONE);
    assert.deepStrictEqual(main.take(), []);
});

check("a show stays shut and asks for Full Keyboard", () => {
    doc.activeElement = field();
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(main.take(), []);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: true, done: false, button: false});
    assert.deepStrictEqual(poll(true), NONE);
});

check("Steam showing again for the field that keeps its focus isn't a new ask", () => {
    clock += 5000;
    api().poll(true);
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(main.take(), []);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: false, done: false, button: false});
});

check("the user's own press in that window asks again for the same field", () => {
    for (const kind of ["pointerdown", "vgp_onbuttondown"]) {
        clock += 5000;
        api().poll(true);
        doc.fire(kind);
        clock += 300;
        main.SetVirtualKeyboardShownInternal(true);
        assert.deepStrictEqual(main.take(), [], kind);
        assert.deepStrictEqual(poll(true), {kept: 1, ask: true, done: false, button: false}, kind);
    }
});

check("a press long before, or in another window, doesn't", () => {
    doc.fire("pointerdown");
    clock += 1001;
    api().poll(true);
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: false, done: false, button: false});
    clock += 5000;
    api().poll(true);
    otherDoc.fire("pointerdown");
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: false, done: false, button: false});
});

check("another field asks, and so does this one once focus left it", () => {
    const first = doc.activeElement;
    doc.activeElement = field();
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: true, done: false, button: false});
    doc.activeElement = null;
    poll(true);
    doc.activeElement = first;
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: true, done: false, button: false});
});

check("Steam putting its keyboard away after an ask is said, once, and passes", () => {
    main.SetVirtualKeyboardShownInternal(false);
    assert.deepStrictEqual(main.take(), [false]);
    assert.deepStrictEqual(poll(true), {kept: 0, ask: false, done: true, button: false});
    main.SetVirtualKeyboardShownInternal(false);   // no ask out: nothing to say
    assert.deepStrictEqual(poll(true), NONE);
});

check("between polls the last word counts: away then asked asks, asked then away is done", () => {
    doc.activeElement = field();
    main.SetVirtualKeyboardShownInternal(true);
    poll(true);
    main.SetVirtualKeyboardShownInternal(false);
    doc.activeElement = field();
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: true, done: false, button: false});
    doc.activeElement = field();
    main.SetVirtualKeyboardShownInternal(true);
    main.SetVirtualKeyboardShownInternal(false);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: false, done: true, button: false});
    main.take();
});

check("an ask with no field focused (a game's, Steam's keyboard button) asks every time", () => {
    doc.activeElement = {tagName: "BODY"};
    for (let i = 0; i < 2; i++) {
        clock += 5000;
        api().poll(true);
        main.SetVirtualKeyboardShownInternal(true);
        assert.deepStrictEqual(main.take(), []);
        assert.deepStrictEqual(poll(true), {kept: 1, ask: true, done: false, button: false});
    }
    main.SetVirtualKeyboardShownInternal(false);
    main.take();
    poll(true);
});

check("out of service, nothing is asked or said", () => {
    doc.activeElement = field();
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(poll(false), {kept: 1, ask: false, done: false, button: false});
    main.SetVirtualKeyboardShownInternal(false);
    assert.deepStrictEqual(poll(false), NONE);
    main.take();
});

check("a window that comes later is taken in on the next poll", () => {
    const lateDoc = makeDoc(), late = new Manager("valve.steam.gamepadui.appoverlay.123", lateDoc);
    const noDoc = new Manager("valve.steam.gamepadui.barpopup", null);
    noDoc.m_ownerWindow = undefined;   // not set up yet: looked at again
    root.SteamUIStore.WindowStore.SteamUIWindows.push({VirtualKeyboardManager: late}, {VirtualKeyboardManager: noDoc});
    poll(true);
    late.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(late.take(), []);
    noDoc.SetVirtualKeyboardShownInternal(true);
    noDoc.SetVirtualKeyboardShownInternal(false);
    assert.deepStrictEqual(noDoc.take(), [true, false]);
    noDoc.m_ownerWindow = {document: makeDoc()};
    poll(true);
    noDoc.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(noDoc.take(), []);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: true, done: false, button: false});
});

check("a window that throws keeps Steam's keyboard, and the others are still served", () => {
    const broken = {get m_Instance() { throw Error("gone"); }};
    root.SteamUIStore.WindowStore.SteamUIWindows.unshift({VirtualKeyboardManager: broken});
    assert.deepStrictEqual(poll(false), NONE);
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: false, done: false, button: false});
    assert.deepStrictEqual(main.take(), [true, false]);
    root.SteamUIStore.WindowStore.SteamUIWindows.shift();
});

check("without renewal it takes itself out, and Steam's keyboard is Steam's", () => {
    poll(true);
    clock += 1501;
    main.SetVirtualKeyboardShownInternal(true);   // the lease lapsed: through, before the timer even ran
    assert.deepStrictEqual(main.take(), [true]);
    for (const fn of timers) fn();
    assert.strictEqual(api(), undefined);
    assert.ok(!Object.prototype.hasOwnProperty.call(main, "SetVirtualKeyboardShownInternal"));
    assert.strictEqual(doc.count(), 0);
});

check("a second install takes the first out", () => {
    assert.strictEqual(install(root, 1500), true);
    const first = api();
    assert.strictEqual(install(root, 1500), true);
    assert.notStrictEqual(api(), first);
    assert.strictEqual(first.poll(true), null);
    assert.strictEqual(doc.count(), 2);   // the second's two, the first's gone
    api().dispose();
    assert.strictEqual(doc.count(), 0);
});

check("SteamOS's keyboard button for a Frame window: Steam's keyboard put away, the press reported", () => {
    const statusFns = [], hides = [];
    root.SteamClient = {OpenVR: {Keyboard: {
        RegisterForStatus(fn) { statusFns.push(fn); return {unregister() { statusFns.splice(statusFns.indexOf(fn), 1); }}; },
        Hide() { hides.push(1); },
    }}};
    main.m_bIsVirtualKeyboardShowing.Value = false;   // left up by an earlier check: not this one's
    main.take();
    assert.strictEqual(install(root, 1500), true);
    const fire = (...a) => { for (const fn of [...statusFns]) fn(...a); };
    const text = {get length() { throw Error("the text was read"); }};
    poll(false);
    fire(true, 13, text, 0, false, "gamescope.gamescope-0.window.114");   // not in service: Steam's
    assert.strictEqual(hides.length, 0);
    assert.deepStrictEqual(poll(true), NONE);
    fire(true, 13, text, 0, false, "gamescope.gamescope-0.window.114");
    assert.strictEqual(hides.length, 1);
    assert.deepStrictEqual(poll(true), {kept: 1, ask: false, done: false, button: true});
    assert.deepStrictEqual(poll(true), NONE);
    fire(false, 13, text, 0, false, "");                                   // its own close: nothing
    fire(true, 0, text, 0, true, "valve.steam.gamepadui.main");            // not a Frame window
    fire(true, 1, text, 0, true, "steamlink_openvr-overlay");              // a stream: Steam's
    assert.strictEqual(hides.length, 1);
    assert.deepStrictEqual(poll(true), NONE);
    fire(true, 13, text, 0, false, "valve.steam.desktopgame.620");
    assert.deepStrictEqual(poll(true), {kept: 1, ask: false, done: false, button: true});
    root.SteamClient.OpenVR.Keyboard.Hide = () => { throw Error("gone"); };   // not put away: Steam's serves it
    fire(true, 13, text, 0, false, "gamescope.gamescope-0");
    assert.deepStrictEqual(poll(true), NONE);
    root.SteamClient.OpenVR.Keyboard.Hide = () => { hides.push(1); };
    clock += 1501;                                                         // the lease lapsed: Steam's again
    fire(true, 13, text, 0, false, "gamescope.gamescope-0");
    assert.strictEqual(hides.length, 2);                                   // the two presses before only
    api().dispose();
    assert.strictEqual(statusFns.length, 0);
    delete root.SteamClient;
});

process.exit(failures ? 1 : 0);
