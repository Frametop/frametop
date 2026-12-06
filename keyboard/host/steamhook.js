// Frametop's Steam hook (keyboard/host/steamhook.py installs it): Full Keyboard is the keyboard
// in Steam too (user, 2026-11-28: "make it the keyboard across the board"), so Steam's own stays
// shut and what it's asked for goes to Full Keyboard. Evaluated in Steam's SharedJSContext. It
// never reads a field's text.
//
// Each Steam window's VirtualKeyboardManager shows and hides Steam's keyboard through
// SetVirtualKeyboardShownInternal(open). While ft-kbhost renews the lease and says Frametop's
// keyboard is in service (poll(shut)), a show doesn't happen, and a keyboard of Steam's that's up
// is closed. A show is an ask for Full Keyboard instead, which poll() reports: ft-kbhost passes
// it to the relay, whose Keyboard setting decides as for a text field on the desktop, and Full
// Keyboard types into Steam as a keyboard does (its own output, to gamescope's focus). Steam
// shows again for a field that keeps its focus (its window taking focus back, say): that's the
// same ask, so a keyboard the user closed stays closed until they press in that Steam window
// again (a laser's or finger's tap, a gamepad's button) or focus moves to another field. Steam's
// hide after an ask is reported too: the field is done. SteamOS's keyboard button (the
// dashboard's) with one of the Frame's own windows in front reaches no manager: Steam opens its
// VR keyboard for that window directly (SteamClient.OpenVR.Keyboard's status: open, flags 13,
// not dispatched to SteamVR, the window's overlay key; Full Keyboard's own replacement takes the
// same request). While in service that keyboard is put away at once and the press is reported
// as a button press. Without renewal for leaseMs the hook takes itself out, and Steam's keyboard
// is Steam's again, as SteamOS has it.
(function install(root, leaseMs) {
    "use strict";
    const NAME = "__frametopKeyboardV1", TAP_MS = 1000;
    if (root[NAME]) root[NAME].dispose();
    const now = () => root.performance.now();
    const own = key => typeof key === "string" && (key === "valve.steam.gamepadui.main" ||
        key === "valve.steam.gamepadui.barpopup" || key.startsWith("valve.steam.gamepadui.appoverlay."));
    const managers = () => {
        const windows = root.SteamUIStore?.WindowStore?.SteamUIWindows;
        return Array.isArray(windows) ? windows.map(w => w?.VirtualKeyboardManager).filter(Boolean) : [];
    };
    const field = e => !!e && (e.tagName === "INPUT" || e.tagName === "TEXTAREA" || e.isContentEditable === true);
    let lease = now() + leaseMs, shut = false, kept = 0, ask = false, done = false, disposed = false;
    let button = false;  // the keyboard button was pressed for one of the Frame's own windows
    let wanting = null;   // the manager whose ask is out, until Steam hides for it
    const undo = [], hooked = new WeakSet();
    const pressed = new WeakMap();   // manager -> when the user last pressed in its window
    const asked = new WeakMap();     // manager -> {element, at}: the focused element it last asked for
    const PRESSES = ["pointerdown", "vgp_onbuttondown"];
    const fresh = () => !disposed && now() < lease;

    function hook(object, key, wrap) {
        const descriptor = Object.getOwnPropertyDescriptor(object, key), original = object[key];
        if (typeof original !== "function" || descriptor && !descriptor.configurable && !descriptor.writable)
            throw Error("steam-hook-readonly");
        const replacement = wrap(original);
        Object.defineProperty(object, key, {configurable: true, writable: true, value: replacement});
        undo.push(() => {
            if (object[key] !== replacement) return;
            if (descriptor) Object.defineProperty(object, key, descriptor);
            else delete object[key];
        });
    }
    // A window whose overlay key isn't known yet is looked at again on the next poll.
    function adopt(manager) {
        if (hooked.has(manager)) return;
        const key = manager.m_Instance?.GetVROverlayKey?.(), d = manager.m_ownerWindow?.document;
        if (!own(key) || typeof manager.SetVirtualKeyboardShownInternal !== "function" ||
            typeof d?.addEventListener !== "function") return;
        hooked.add(manager);
        const press = () => pressed.set(manager, now());
        for (const kind of PRESSES) d.addEventListener(kind, press, true);
        undo.push(() => { for (const kind of PRESSES) d.removeEventListener(kind, press, true); });
        hook(manager, "SetVirtualKeyboardShownInternal", original => function(open, ...args) {
            if (open && shut && fresh()) {
                kept++;
                try { want(manager); } catch (_) { /* no ask: the keyboard button still opens it */ }
                return undefined;  // Full Keyboard, not Steam's
            }
            if (!open && wanting === manager) {
                wanting = null;
                ask = false;
                done = true;
            }
            return original.call(this, open, ...args);
        });
    }
    // A show Steam's keyboard didn't get is an ask for Full Keyboard, but not the same field's
    // again with no press of the user's since (Steam asking by itself).
    function want(manager) {
        const e = manager.m_ownerWindow?.document?.activeElement, last = asked.get(manager), at = pressed.get(manager);
        if (last && field(e) && last.element === e && !(at > last.at && now() - at < TAP_MS)) return;
        asked.set(manager, {element: e, at: now()});
        wanting = manager;
        ask = true;
        done = false;
    }
    // The field asked for lost its focus: its next focus asks again.
    function forget(manager) {
        const last = asked.get(manager);
        if (last && manager.m_ownerWindow?.document?.activeElement !== last.element) asked.delete(manager);
    }
    // Steam's keyboard, up as Frametop's comes into service, goes down as Steam's own close button
    // puts it down.
    function close(manager) {
        if (!hooked.has(manager) || manager.m_bIsVirtualKeyboardShowing?.Value !== true) return;
        manager.SetVirtualKeyboardShownInternal(false);
        kept++;
    }
    function each(step) {
        for (const manager of managers()) {
            try { step(manager); } catch (_) { /* that window keeps Steam's keyboard */ }
        }
    }
    function dispose() {
        if (disposed) return;
        disposed = true;
        root.clearInterval(timer);
        for (const step of undo.reverse()) { try { step(); } catch (_) { /* gone with its window */ } }
        if (root[NAME]?.dispose === dispose) delete root[NAME];
    }
    // The keyboard button's request, from Steam's keyboard status. Its text (the third
    // argument) is never read.
    const LOCAL_KEY = /^(?:gamescope\.gamescope-[0-9]+(?:\.window\.[0-9]+)?|valve\.steam\.desktopgame\.[0-9]+)$/;
    const keyboard = root.SteamClient?.OpenVR?.Keyboard;
    function status(open, flags, _text, _app, dispatch, key) {
        if (open !== true || !shut || !fresh() || flags !== 13 || dispatch !== false ||
            typeof key !== "string" || !LOCAL_KEY.test(key)) return;
        try { keyboard.Hide(); } catch (_) { return; }  // not put away: Steam's keyboard serves it
        kept++;
        button = true;
    }
    if (typeof keyboard?.RegisterForStatus === "function" && typeof keyboard.Hide === "function") {
        try {
            const registration = keyboard.RegisterForStatus(status);
            undo.push(() => {
                if (typeof registration === "function") registration();
                else registration?.unregister?.();
            });
        } catch (_) { /* the button keeps Steam's keyboard */ }
    }
    const timer = root.setInterval(() => { if (!fresh()) dispose(); }, 250);
    each(adopt);
    root[NAME] = {
        dispose,
        // Renews the lease, says whether Frametop's keyboard is in service (Steam's then stays
        // shut), and returns what happened since the last poll: {kept, ask, done, button}. kept:
        // how many shows it kept shut or closed; ask: Steam asked for a keyboard; done: Steam put
        // its own away after an ask, with no ask since; button: the keyboard button was pressed
        // for one of the Frame's own windows.
        poll(inService) {
            if (disposed) return null;
            lease = now() + leaseMs;
            const was = shut;
            shut = inService === true;
            each(adopt);
            each(forget);
            if (shut && !was) each(close);
            if (!shut) wanting = null;
            const out = {kept, ask: shut && ask, done: shut && done, button: shut && button};
            kept = 0;
            ask = done = button = false;
            return out;
        },
    };
    return true;
})
