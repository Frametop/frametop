// Frametop's Steam hook (keyboard/host/steamhook.py installs it): Steam's own keyboard stays shut
// while typing goes to Frametop's panels (a screen of the desktop, a remote display, an app's
// panel), where Full Keyboard is the keyboard. Evaluated in Steam's SharedJSContext. It never
// looks at a field or its text.
//
// Each Steam window's VirtualKeyboardManager shows and hides Steam's keyboard through
// SetVirtualKeyboardShownInternal(open). While ft-kbhost renews the lease and says typing is
// Frametop's (poll(shut)), a show Steam makes on its own doesn't happen (its window taking focus
// back with a field still focused, say), and a keyboard up as typing goes to Frametop is closed.
// Steam's keyboard is otherwise Steam's alone, as SteamOS has it (user, 2026-11-28: "leave the
// steam keyboard alone for steam menus"): a show within TAP_MS of the user's own press in that
// Steam window (a laser's or finger's tap, a gamepad's button) always happens, whatever typing
// did before: they're in Steam's menu. Without renewal for leaseMs the hook takes itself out.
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
    let lease = now() + leaseMs, shut = false, kept = 0, disposed = false;
    const undo = [], hooked = new WeakSet(), pressed = new WeakMap();   // pressed: manager -> when, in its window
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
            if (open && shut && fresh() && !(now() - pressed.get(manager) < TAP_MS)) {
                kept++;
                return undefined;  // typing is Frametop's: no keyboard of Steam's over it
            }
            return original.call(this, open, ...args);
        });
    }
    // Steam's keyboard, up as typing goes to Frametop's panels, goes down as Steam's own close
    // button puts it down.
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
    const timer = root.setInterval(() => { if (!fresh()) dispose(); }, 250);
    each(adopt);
    root[NAME] = {
        dispose,
        // Renews the lease, says whether typing is Frametop's (Steam's keyboard then stays shut),
        // and returns {kept}: how many shows it kept shut or closed since the last poll.
        poll(typingIsFrametops) {
            if (disposed) return null;
            lease = now() + leaseMs;
            const was = shut;
            shut = typingIsFrametops === true;
            each(adopt);
            if (shut && !was) each(close);
            const out = {kept};
            kept = 0;
            return out;
        },
    };
    return true;
})
