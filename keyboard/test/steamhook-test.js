// steamhook.js in a fake Steam window, under node (test_steamhook.py runs it):
//   node keyboard/test/steamhook-test.js keyboard/host/steamhook.js
// Steam's parts are stand-ins with the names the hook reaches for: SteamUIStore's windows and
// their VirtualKeyboardManager (its show on the prototype, as Steam's is, and whether it's up
// in m_bIsVirtualKeyboardShowing), and each window's document for the user's presses.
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

check("it goes in, and only into Steam's own windows", () => {
    assert.strictEqual(install(root, 1500), true);
    assert.deepStrictEqual(poll(false), {kept: 0});
    assert.ok(Object.prototype.hasOwnProperty.call(main, "SetVirtualKeyboardShownInternal"));
    assert.ok(!Object.prototype.hasOwnProperty.call(other, "SetVirtualKeyboardShownInternal"));
    assert.strictEqual(otherDoc.count(), 0);
});

check("while typing is Steam's, its keyboard is its own", () => {
    main.SetVirtualKeyboardShownInternal(true);
    main.SetVirtualKeyboardShownInternal(false);
    assert.deepStrictEqual(main.take(), [true, false]);
    assert.deepStrictEqual(poll(false), {kept: 0});
});

check("a keyboard up as typing goes to Frametop's panels is closed, once", () => {
    main.SetVirtualKeyboardShownInternal(true);
    main.take();
    assert.deepStrictEqual(poll(true), {kept: 1});
    assert.deepStrictEqual(main.take(), [false]);
    assert.deepStrictEqual(poll(true), {kept: 0});
    assert.deepStrictEqual(main.take(), []);
});

check("a show Steam makes on its own stays shut while typing is Frametop's", () => {
    clock += 5000;
    api().poll(true);
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(main.take(), []);
    assert.deepStrictEqual(poll(true), {kept: 1});
    main.SetVirtualKeyboardShownInternal(false);   // a hide always goes through
    assert.deepStrictEqual(main.take(), [false]);
});

check("a show after the user's own press in Steam's window opens, and stays open", () => {
    for (const kind of ["pointerdown", "vgp_onbuttondown"]) {
        clock += 5000;
        api().poll(true);
        doc.fire(kind);
        clock += 300;
        main.SetVirtualKeyboardShownInternal(true);
        assert.deepStrictEqual(main.take(), [true], kind);
        assert.deepStrictEqual(poll(true), {kept: 0}, kind);   // not closed: typing didn't move since
        assert.deepStrictEqual(main.take(), [], kind);
        main.SetVirtualKeyboardShownInternal(false);
        main.take();
    }
});

check("a press long before doesn't open it", () => {
    doc.fire("pointerdown");
    clock += 1001;
    api().poll(true);
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(main.take(), []);
    poll(true);
});

check("a press in another window doesn't open this one's", () => {
    clock += 5000;
    api().poll(true);
    otherDoc.fire("pointerdown");
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(main.take(), []);
    poll(true);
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
    poll(true);
});

check("a window that throws keeps Steam's keyboard, and the others are still served", () => {
    const broken = {get m_Instance() { throw Error("gone"); }};
    root.SteamUIStore.WindowStore.SteamUIWindows.unshift({VirtualKeyboardManager: broken});
    assert.deepStrictEqual(poll(false), {kept: 0});
    main.SetVirtualKeyboardShownInternal(true);
    assert.deepStrictEqual(poll(true), {kept: 1});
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

process.exit(failures ? 1 : 0);
