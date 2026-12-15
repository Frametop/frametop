"""ft-kbhost's policy: what Full Keyboard (hosted) shows, where, and where its typing goes.

Typing goes:
- to Frametop's desktop while the relay says typing goes there: the sink, then the relay as
  "kbtext" and "kbkey" (keys.py);
- otherwise to gamescope's keyboard focus (Steam, games, gamescope apps): the keyboard's own
  output (libei), with the sink off.

It opens when the relay says ("kb show", from ft-screens' "vrkeyboard" commands, placed by
placement.spot). It closes for "kb hide", when the screens it opened over hide, and while
Steam's PIN lock holds (it then opens for nothing).

It's Steam's keyboard too (user, 2026-11-28: "make it the keyboard across the board"). While the
relay says so (the third word: every Keyboard setting but "never"), Steam's own stays shut
(steam.shut, steamhook), and what Steam asks its keyboard for (a text field of its own, a game)
goes to the relay as "kbsteam 1", which opens this one as it would for a text field on the
desktop; Steam putting its own away goes as "kbsteam 0". SteamOS's keyboard button (the
dashboard's) goes as "kbsteam button", which opens it with a keyboard connected too, or, while it
shows, closes it here (issue 124). Not while Steam's PIN lock holds, whose screen needs Steam's
keyboard.

Outside the dashboard the glass (glass.py) forwards virtual lasers. The relay sends fingertips.
Full Keyboard reads the Frame controllers itself.

Collaborators come in (DIP): keyboard (hosted.Hosted's send), relay (relaylink.RelayLink),
steam (steamhook.SteamHook's shut), allowed (ft_pinlock.allowed), glass (glass.Glass), clock.
"""
import collections
import time

import keys
import placement
from touch import Touch

PIN_EVERY = 0.25
ECHO_WAIT = 1.0        # s: the target event a request causes comes well within this (one local round trip)


class Host:
    def __init__(self, keyboard, relay, steam, allowed, clock=time.monotonic, glass=None):
        self.keyboard, self.relay, self.steam, self.allowed = keyboard, relay, steam, allowed
        self.clock = clock
        self.glass = glass
        self.touch = Touch(self.send, self.hide)
        self.visible = False
        self.geometry = None          # (matrix, width, height)
        self.pending_spot = None      # (kind, pose) to place once geometry is known
        self.ready = False            # a keyboard process has said ready (it refuses requests before)
        self.early_show = None        # (kind, pose) of a show asked for before that: sent once it's ready
        self.desktop = self.surface = self.shut = False   # the relay's word: "kb DESKTOP SURFACE SHUT"
        self.opened = False           # shown, or asked to show
        self.route = None             # "desktop" | "normal"
        self.context = None
        self.sink = False             # None: not known (a Stop may have raced the end of a context)
        self.stopped = None           # (route, context) the panel's "Stop shell typing" ended
        # The keyboard sends a target event for every sink change and context it's given, and for
        # the panel's "Stop shell typing": (owner, sent_at) for those our requests will cause.
        self.echoes = collections.deque()
        self.pin_ok, self.pin_checked = True, -1.0

    def send(self, op, **fields):
        if op == "sink":
            self.echoes.append(("sink" if fields.get("on") else "normal", self.clock()))
        elif op == "context" or (op == "show" and "context" in fields) or (op == "hide" and fields.get("end_context")):
            self.echoes.append(("sink" if self.sink else "normal", self.clock()))
        return self.keyboard.send(op, **fields)

    def is_echo(self, owner):
        """Whether a target event is one our own request caused (else it's the user's)."""
        stale = self.clock() - ECHO_WAIT
        while self.echoes and self.echoes[0][1] < stale:
            self.echoes.popleft()   # a request that was refused, or an echo that didn't come
        if self.echoes and self.echoes[0][0] == owner:
            self.echoes.popleft()
            return True
        self.echoes.clear()         # out of step: what it says now is what holds
        return False

    # ---- where typing goes
    def want_route(self, now):
        return "desktop" if self.desktop and self.relay.fresh(now) else "normal"

    def update_route(self, now):
        route = self.want_route(now)
        context = "desktop" if route == "desktop" else None
        if route == self.route and context == self.context:
            return
        if (route, context) == self.stopped:
            return  # the user stopped shell typing for this one: gamescope's, until it changes
        self.stopped = None
        sink = route != "normal"
        if sink != self.sink:
            self.send("sink", on=sink)
            self.sink = sink   # before the context below, whose echo says it
        self.send("context", context=context, hints={"purpose": "text"} if context else {})
        self.route, self.context = route, context

    # ---- presentation
    def show(self, now, kind=None, pose=None):
        if not self.pin_ok:
            return
        if not self.ready:
            # The keyboard is still starting (the relay heard our hello and opened it at once: a
            # keyboard brought back after a quit, input/kb_revive.py). It would refuse this: no_hello.
            self.early_show = (kind, pose)
            return
        self.opened = True
        self.update_route(now)
        if kind and pose:
            if self.geometry:
                self.place(kind, pose)
            else:
                self.pending_spot = (kind, pose)
        elif not self.visible:
            self.send("recenter")
        # No context here: update_route set it with its hints, and a show's context comes without them.
        self.send("show", view="keyboard")

    def show_glass(self):
        if self.glass:
            self.glass.show(self.visible)

    def place(self, kind, pose):
        width, height = self.geometry[1:3]
        self.send("set_pose", matrix=placement.spot(kind, pose, width, height))

    def hide(self):
        self.touch.hidden()
        self.send("hide", end_context=True)
        self.opened = False
        self.route = self.context = None  # the context ended; the next show sets one
        self.sink = None                  # and the sink: a Stop it raced no longer names a context

    def shut_steam(self, now):
        """Steam's keyboard stays shut while the relay says Frametop's is in service, on its fresh
        word only (a stopped relay doesn't hold it shut), and never over Steam's PIN screen."""
        self.steam.shut = self.shut and self.pin_ok and self.relay.fresh(now)

    # ---- from Steam (steamhook)
    def on_steam(self, now, what):
        """Steam asked for a keyboard ("ask"), or put its own away after asking ("done"), or
        SteamOS's keyboard button was pressed ("button"), which opens Full Keyboard or, while
        it shows, closes it, as the button does with Full Keyboard's own replacement."""
        self.shut_steam(now)
        if not self.steam.shut:
            return
        if what == "button" and self.visible:
            self.hide()
        elif what == "button":
            self.relay.steam_button()
        else:
            self.relay.steam(what == "ask")

    # ---- from the relay
    def on_relay(self, now, words):
        if len(words) == 3 and all(w in ("0", "1") for w in words):
            surface = words[1] == "1"
            self.desktop, self.shut = words[0] == "1", words[2] == "1"
            if self.surface and not surface and self.visible:
                self.hide()  # Frametop paused
            self.surface = surface
            self.shut_steam(now)
            if self.visible:
                self.update_route(now)
        elif words[:1] == ["show"]:
            pose = placement.matrix(words[2:]) if len(words) == 14 and words[1] in ("head", "dash") else None
            self.show(now, words[1] if pose else None, pose)
        elif words == ["hide"]:
            self.early_show = None
            if self.visible or self.opened:
                self.hide()
        elif words[:1] == ["poke"]:
            self.poke(now, words[1:])
        elif words[:1] == ["turn"] and self.visible:
            self.touch.turn(now, words[1:])

    def on_glass(self, now, words):
        if words == ["dashboard"]:
            # The glass has withdrawn mid-gesture. No old press, X or drag may follow it.
            self.touch.hidden()
            self.glass.hold(False)
        elif words == ["native"]:
            # A controller can take over from a resting hover without waiting for IDLE.
            # Its arrival mustn't cancel a swipe or a drag in progress.
            if not self.touch.pressed and not self.touch.drags and not self.touch.on_x:
                self.touch.native()
        else:
            self.poke(now, words)

    def poke(self, now, words):
        """A fingertip or a laser on the panel (the glass's words, and the relay's "kb poke")."""
        if not self.visible:
            return
        self.touch.poke(now, words, self.geometry)
        if self.glass:
            self.glass.hold(bool(self.touch.drags))

    # ---- from the keyboard
    def on_keyboard(self, now, message):
        event = message.get("event")
        if event == "ready":
            # A keyboard process (again, after an update or rollback): hidden, with no sink,
            # context, placement or forwarded pointer until they're sent again.
            self.visible = False
            self.sink = False
            self.route = self.context = self.stopped = None
            self.opened = False
            self.geometry = self.pending_spot = None
            self.show_glass()
            self.echoes.clear()
            self.touch.reset()
            self.ready = True
            if self.early_show:
                spot, self.early_show = self.early_show, None
                self.show(now, *spot)
        elif event == "visibility":
            visible = message.get("visible") is True
            if visible != self.visible:
                self.visible = visible
                self.show_glass()
                self.relay.hello(visible)
                if not visible:  # the user's X, a lease or tracking loss: nothing holds it now
                    self.touch.hidden()
                    self.opened = False
                    self.route = self.context = None
                    self.sink = None
        elif event == "geometry":
            matrix, width, height = message.get("matrix"), message.get("width"), message.get("height")
            if (isinstance(matrix, list) and len(matrix) == 3 and isinstance(width, (int, float))
                    and isinstance(height, (int, float)) and width > 0 and height > 0):
                case = message.get("keys_uv")   # the case, whose bottom edge tops the move handle
                top = bottom = None
                if isinstance(case, dict) and all(isinstance(case.get(k), (int, float)) for k in ("v", "height")):
                    top = float(case["v"])
                    bottom = top + float(case["height"])
                self.geometry = (matrix, float(width), float(height), bottom, top)
                if self.glass:
                    self.glass.place(*self.geometry[:3])
                if self.pending_spot:
                    self.place(*self.pending_spot)
                    self.pending_spot = None
        elif event == "target":
            # "Stop shell typing" on the panel: typing goes to gamescope until the route changes.
            # The keyboard also sends one for each sink and context request: those aren't it, and
            # nor is a late one for a context that's gone (a Stop names the context it stopped).
            owner = message.get("owner")
            if (not self.is_echo(owner) and owner == "normal" and self.sink
                    and self.context is not None and message.get("context") == self.context):
                self.stopped = (self.route, self.context)
                self.sink = False
                self.route = "normal"
        elif event in ("commit", "key"):
            self.on_typed(now, message)

    def on_typed(self, now, message):
        context, seq = message.get("context"), message.get("seq")
        ack = lambda ok: self.send("ack" if ok else "reject", context=context, seq=seq)  # noqa: E731
        if context is None or context != self.context:
            ack(True)  # for a context that ended: dropped
            return
        if message["event"] == "commit":
            text = message.get("text")
            ack(not isinstance(text, str) or self.relay.text(now, text))
            return
        name, modifiers = message.get("key"), message.get("modifiers") or []
        if not isinstance(name, str) or not isinstance(modifiers, list):
            ack(True)
        else:
            ok = True
            for code, down in keys.presses(name, modifiers):
                ok = self.relay.key(now, code, down) and ok
            ack(ok)

    # ---- timers
    def tick(self, now):
        if now - self.pin_checked >= PIN_EVERY:
            self.pin_checked = now
            ok = self.allowed()
            if self.pin_ok and not ok and (self.visible or self.opened):
                self.hide()
            self.pin_ok = ok
        self.shut_steam(now)
        if self.visible:
            self.update_route(now)
        self.touch.tick(now)
        if self.glass:
            self.glass.hold(bool(self.touch.drags))
        self.relay.flush()

