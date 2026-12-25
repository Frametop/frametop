# Steam PIN protection (experimental)

**Experimental, opt-in; basic app-preserving lock/unlock wearer-tested.** The running
desktop is unchanged until the new components are installed, restarted and
`STEAM_PIN_LOCK=1` is set in the configuration file. Default is off while this
internal Steam API integration is experimental. Use the screens backend; the
gamescope backend is refused in protected mode rather than silently unprotected.

**Turning it on (issue 66, 2026-11-20).** Frametop Settings, Steam & notifications,
"Steam's lock screen": "While Steam is locked: Hide Frametop (experimental)" sets
`STEAM_PIN_LOCK` in `~/.config/frametop.conf` and applies when the desktop starts
again (its Restart desktop button). It needs the guard installed
(`desktops.sh install` puts in `frametop-pin-lock.service`) and a PIN set in
Steam's own Security settings. With the gamescope backend the switch refuses to
turn on, since the session would refuse to start. Turned on in an unlocked
session, Frametop shows as soon as the guard reads Steam's unlocked state.

**Cold-boot fix hardware-tested once (2026-12-25).** Earlier revisions could show
Frametop for about a second before Steam's PIN screen on a cold boot ("Cold-boot
regression", below). This revision closes that startup window by requiring an
observed mandatory PIN prompt for each new Steam UI session, with boot-local
evidence for warm guard restarts. On a dedicated 2026-12-25 cold-boot test the
wearer confirmed no pre-PIN Frametop flash; the guard logged
`awaiting-mandatory-lock`, `locked (steam-locked)`, then
`unlocked (verified-steam-session)`, and saved matching boot-local proof. Warm
guard restart with matching proof and one idle sleep/PIN-on-wake resume also
passed; repeat boots, Steam UI restarts, prolonged suspend and mismatch rejection
still need testing.

Why not KWin's own lock screen: the nested KWin starts with `--no-lockscreen`
(`session/frametop-session.sh`). Its lock screen would ask for the Linux
account's password, not Steam's PIN (a SteamOS user may have none set), and
nothing would start it when Steam locks: Steam's PIN screen isn't a logind lock
(see below). It would be a second password next to Steam's PIN, which this
feature avoids.

## Behavior

- Steam's existing PIN remains the only unlock authority. No second password.
- Unknown, locked, stale, disconnected or reset state denies access. With PIN
  locking configured, each new Steam UI session must first show a mandatory lock
  and then dismiss it before inactive flags permit access. Warm observer restarts
  can reuse private, boot-local evidence for that same UI session, but still
  require a fresh valid inactive snapshot. **It never requests a PIN
  screen, locks or unlocks Steam, or submits credentials. Steam alone owns those
  actions.** An absent prompt without initialized settings is not enough.
- Screens, floating windows, popups, controls and compositor-owned guides hide;
  desktop input is rejected. Full Keyboard hides and cancels input, leaving
  Steam's own keyboard available. Frunner and the hand/gaze panel views also hide.
- Pending presses are released before focus is cleared; locked overlay events
  are drained, including the first unlocked tick. Hand gesture/hold state resets.
- The compositor, nested KWin and apps remain running, with all application
  memory and unsaved work intact. Layout/profile metadata may update behind the
  gate; normal hide/show/resume cannot override the security gate. Locking never
  stops or restarts the desktop, uses SIGSTOP or freezes application cgroups.
- **Remote desktop serving and notification forwarding are unavailable for the
  entire protected session**, even when unlocked. These independent channels are
  not secured by hiding VR panels, so this first version refuses them rather than
  allowing a bypass. Incoming remote-display pictures use the same VR gate.
- Audio and background jobs continue, as with a conventional desktop lock. This
  is display/input protection, not a media mute or a suspension of applications.

The installed `session/frametop-pin-lock.service` publishes a private, boot-local
lease. Consumers fail closed without it. A lease is dated from the start of its
Steam query, expires in 750 ms, requires a live publisher and rejects evidence
spanning a suspend (boot and monotonic clocks disagree). A slow or failed query
cannot renew access using old data. No unlock token survives reboot.

`/run/user/UID/frametop-pin-proof` retains only historical authentication evidence
for warm guard restarts. It is private and atomically written after an observed
mandatory lock/dismissal, keyed to the kernel boot ID, Steam UI generation and
boot/monotonic clock epoch. It contains no PIN, Steam ticket or settings object
and is not itself an access lease. The guard always publishes denial first,
validates a fresh query, and discards this history on active lock, unavailable or
inconsistent state, reset, PIN being disabled, a scheduling gap, suspend or a
new UI generation. Missing/unsafe/malformed, wrong-boot or pre-suspend history
cannot authorize. A normal guard stop leaves history for its next start; reboot
clears it and uninstall removes it. No-PIN sessions never create this history.

This is **bounded-latency**, not an atomic lock transaction with Steam: normal
queries run every 150 ms, expiry is 750 ms, and an overlay's next processing tick
must hide it. A hung renderer cannot enforce its gate until it runs again. Do not
claim protection against a compromised/hung SteamVR compositor or same-user code.
Measure actual lock latency and test runtime-failure behavior before deployment.

## What was found

The nested KWin starts with its own lock screen disabled. Autostart waits for
SteamVR, not for Steam authentication. Linux logind's locked hint is not evidence
of the Steam six-digit PIN state. Steam owns the host screen-saver D-Bus name on
the investigated Frame, but its advertised GetActive method returns an error.

Steam's SharedJSContext exposes `securitystore.IsLockScreenActive()`. Existing
Frametop tools already use the local Chrome DevTools connection through
`steam/steamui.py`. Steam's UI source initializes active lock props to null before
it loads settings and mounts its initial PIN screen: **false alone is not proof
of unlock**. A dialog can also be cancellable, or a PIN-reset flow can clear it.

**Cold-boot regression reproduced (2026-11-11):** trusting loaded-settings and
inactive flags alone caused a visible flash before Steam mounted its PIN prompt.
On a cold boot with that policy the wearer briefly saw Frametop before Steam's PIN
screen: the guard logged `unlocked (steam-unlocked)` at boot +48.8 s and
`locked (steam-locked)` at +49.7 s, about 0.9 s later. That policy was unsafe,
not merely unverified; a fixed delay would not make those flags an
authentication-completed signal. A Steam client restart initializes the same way
and is untested.

The correction restores mandatory-lock/dismissal evidence for each new Steam UI
session and retains it only in the boot-local history described above. An ordinary
guard restart can recover without another lock cycle once that UI session has
authenticated. First installation into an already-unlocked session with no such
history cannot infer authentication: use one normal Steam lock/unlock cycle.
There is no fixed startup grace period and no prompt requested by Frametop. On
2026-12-25 a dedicated cold-boot test booted at 19:25:01 and showed no pre-PIN
Frametop flash; the guard logged `unknown (awaiting-mandatory-lock)` at 19:25:22,
`locked (steam-locked)` at 19:25:23 and `unlocked (verified-steam-session)` at
19:25:34 after the wearer's normal PIN unlock, which created boot-matching history
in `/run/user/UID/frametop-pin-proof`. That test validates this startup path once;
repeat boots and the wider matrix below remain open before calling the whole
feature general-use ready.

**Warm guard restart (2026-12-25):** with that boot-local proof, restarting only
`frametop-pin-lock.service` at 19:32 changed the guard PID (`2009` -> `10215`) and
the new guard immediately logged `unlocked (verified-steam-session)`, with the same
boot ID and Steam UI generation, no lock cycle and no PIN prompt. The wearer
confirmed panels stayed visible and open apps were intact; the compositor, KWin,
Plasma, keyboard, pointer, power, dashpatch, input relay and overlay processes kept
their PIDs. Rejection of mismatched boot/UI/suspend/fresh-query evidence is still
covered only by offline tests.

**Idle sleep and PIN-on-wake (2026-12-25):** the system suspended by itself at
20:03:49 and resumed from a power-key press at 20:26:00 (about 22 minutes asleep).
The guard invalidated its pre-suspend access across the clock gap, then logged
`unknown (awaiting-mandatory-lock)` and `locked (steam-locked)` at resume and
`unlocked (verified-steam-session)` at 20:26:08 after the normal Steam PIN unlock.
The proof recorded after unlock uses the post-suspend boot/monotonic epochs. The
wearer reported the sleep/wake behavior looked good. This covers one ordinary
idle sleep/wake cycle; prolonged suspend and the broader failure matrix remain
open.

The observer in `steam/pin_lock.py` returns only explicit lock/configuration/reset
booleans and the UI context's time origin. It never returns the settings object,
PIN, account name, callback or authentication ticket. The default diagnostic makes
no calls to lock, unlock, change settings or submit credentials. Run locally on the Frame:

```sh
python3 steam/pin_lock.py --seconds 180
```

Output is only state changes: unknown, locked, or unlocked.
Unknown is deliberately not interpreted as unlocked. The diagnostic starts with
no history; it observes a mandatory lock before accepting dismissal. Guard mode
may restore matching boot-local history, but unavailable, malformed, resetting or
inconsistent state still denies access and revokes the historical evidence.
The default read-only probe exits after a bounded duration, at most ten minutes.
`--watch` is the installed guard mode; unlike the diagnostic it publishes access
leases, but all Steam access remains read-only. Short-lived locks entirely
between observations can be missed, so maintain the bounded-latency limitations
above rather than claiming event-perfect observation.
Initialized settings explicitly reporting no Steam PIN configured permit access;
uninitialized settings and active/reset prompts do not.

This is an internal Steam UI API, not a supported authentication API. Two real
PIN cycles were observed continuously: unknown → locked → unlocked. These only
validate detection, not the new enforcement. Cold boot, suspend/resume and the full
input/failure matrix still require wearer testing. Unit tests do not prove
the meaning or completeness of Steam's UI signal.

The feature was installed with an approved one-time
desktop/helper restart, leaving SteamVR running. Its first authentication changed
the live gate from locked to unlocked, and SteamVR reported the desktop screen
and controls visible afterward. The screen initially appeared missing because its
saved position was behind the wearer; bringing it in front resolved that without
restarting anything. In a subsequent real Steam PIN cycle, the wearer confirmed
Frametop disappeared while locked and returned after unlock. KWrite retained its
unsaved text, and KWrite, nested KWin and the compositor kept the same processes.
No screenshots were needed or published.

This validates basic visual concealment/restoration and unsaved-work preservation,
not all input routes, auxiliary panels, lock latency or failure cases. The
2026-12-25 cold-boot test passed once; Steam UI restart and the wider
suspend/resume matrix remain hardware-test gaps and must be completed before
recommending general use. One idle sleep/PIN-on-wake cycle passed on 2026-12-25;
prolonged suspend and the broader wake/failure matrix remain open. This contribution covers Steam PIN protection only, not
a new remote-desktop hosting or client implementation.

An early version actively requested another Steam lock after lost proof. During
the floating-window test, the wearer received repeated prompts; logs showed
unknown states while unlocking, but the exact observation failure was not
reproduced in the next monitored cycle. That behavior was removed: Frametop is
now strictly passive. Fixed diagnostic reason codes identify invalid snapshots,
inconsistent flags, observation gaps/suspend, stale replies
and failed queries without logging raw Steam data or credentials.

In the earlier observed-lock-latch revision, an approved guard-only restart stayed denied without
creating a PIN prompt. The wearer used Steam's configured PIN-on-wake flow via
the headset power button and confirmed Frametop returned normally. Logs showed
unknown (including an observation-gap/suspend invalidation), then a real locked
state and unlocked-after-observed-lock. The original KWrite, KWin, compositor and
keyboard processes remained alive. This verifies passive recovery through that
normal sleep/wake cycle, not cold boot, prolonged suspend or all failure cases.

A further passive sleep/wake cycle started with both a floating KWrite window and
Full Keyboard confirmed visible. Read-only overlay observations showed every
Frametop panel, including Full Keyboard, hidden while denied; the desktop and
floating window returned after unlock. The wearer confirmed that result and
accepted Full Keyboard remaining dismissed rather than reopening automatically.
The wearer subsequently confirmed keyboard typing recovery in another app, and
normal summon/interaction attempts while locked did not reveal Frametop or cause
unexpected edits after unlock. These sequential lease and
overlay queries are not an atomic lock-latency measurement.

A later observer-stop test confirmed the guard inactive, an invalid access lease,
no Frametop overlays visible and unchanged compositor/KWin/keyboard processes.
The extra lock-cycle requirement after restarting that older guard prompted the
earlier fresh-state recovery change described below.

The fresh-state revision was loaded with a guard-only restart while Steam was
already unlocked. It immediately reported unlocked/steam-unlocked and readbacks
showed the desktop and floating windows visible, without a new Steam lock cycle
or PIN prompt. The wearer confirmed it looked correct. The compositor, KWin and
keyboard retained their processes. This checks warm observer startup on the
earlier policy, not cold boot; these results are historical and do not validate
the replacement boot/UI-bound history implementation.

## Intended boundary

The goal is to prevent a person using a PIN-locked headset from viewing or
interacting with an authenticated Frametop desktop. Steam remains the unlock
authority. No second PIN, credential storage or Frametop password dialog.

This is not a boundary against malicious code already running as the same Linux
user, privileged access, other unrestricted Steam applications or disk access.
The existing local DevTools endpoint itself permits same-user UI access. Steam's
PIN is not disk encryption or a Linux login boundary.

## Required before general use

1. Validate actual lock/unlock, cancellation, incorrect PIN (entered only in
   Steam), reset, UI restarts, suspend/resume and boot. Confirm no initial false
   loaded-settings/inactive state can authorize content before Steam's initial
   mandatory prompt. A single hardware cold-boot retest of the 2026-11-11
   regression passed on 2026-12-25; repeat it while testing the rest of the matrix.
   Check Steam client restarts and PIN-on-wake for the same window. One idle
   sleep/PIN-on-wake resume passed on 2026-12-25; prolonged suspend, Steam client
   restarts and PIN-on-wake failure cases remain open. History-bound warm guard
   recovery with matching proof passed on 2026-12-25; fail-closed recovery when
   the settings/lock flags are unavailable or mismatched still needs hardware
   validation.
2. Verify the independent security gate, not ordinary hide/pause. Start denied
   before displaying any sensitive texture or accepting input. Normal
   visibility, profiles, resume and manual startup must not override it.
3. Enforce at every output/input path: screens, floating windows and popups,
   previews/captures, keyboard/clipboard/voice, controller/hand/pointer input,
   notifications and remote desktop. Audit auxiliary overlays and queued events;
   remote services and their start paths must also fail closed. Decide and document
   audio behavior, rather than silently leaving a privacy leak.
4. Use bounded, fresh state with context identity. Lost observer, stale response,
   Steam restart, disconnect or resume invalidates access. Recheck before content
   presentation and input dispatch. Polling/IPC latency is not atomic; measure and
   document it, and prefer an event source that revokes access synchronously where
   available. Do not claim instantaneous protection from a periodic poll.
5. Verify that lock/unlock preserves running apps and unsaved work. Stopping the
   desktop or applications is not an acceptable lock fallback for this feature.
6. Add lifecycle/model tests for lock races, restarts, lost messages and attempts
   to show/resume while denied. Add Steam-update API compatibility checks and
   wearer validation before enabling or publishing.

## Offline checks

```sh
python3 -m unittest discover -s steam/test -p "test_pin_*.py" -v
```

Fifty-seven PIN tests cover delayed initial prompts, mandatory vs cancellable prompts, relocking,
context reload, disconnect, invalid snapshots and booleans, reset/configuration
changes, inconsistent props and avoiding credential fields in the expression.
They also exercise the guard loop using fake Steam, atomic/private lease writing,
missing/bad/stale/dead-publisher leases, unsafe permissions, symlinks and FIFO
rejection. The C test checks matching expiry/suspend rules and actual private-file
reads without touching the real lease. All tests are offline and never send keys
to the production desktop.

The guard-loop tests use deterministic clocks to check scheduling gaps, a suspend
within the lease interval, slow authentication responses and slow no-PIN responses.
None may reuse stale evidence to permit access.
They also reject every guard-side Steam expression except the read-only snapshot,
check that repeated unknown states never request prompts, and verify passive
new UI sessions require an observed mandatory lock cycle. Boot-local history tests
cover private/atomic writes, real guard-loop save/restore, boot/UI mismatch,
suspend, unsafe permissions, symlinks, FIFOs and malformed records. Warm history
never overrides a locked, stale or failed current query. No-PIN sessions still
work with initialized consistent inactive settings and do not manufacture proof.

Integration tripwires check overlay show-call coverage, that the lock path cannot
stop applications, release-before-focus-clear ordering and the independent export
channel guards. They supplement, rather than replace, wearer testing.

An input-relay restart test currently fails its K3 expectation on untouched
upstream as well. This limitation must not be reported as a fully green
repository suite. (The control protocol's recorded fixture, once right only as
root, now holds for any user.)
