"""Fingertips and lasers on Full Keyboard's panel, as the hosted keyboard's forwarded pointer:
ft-screens' pokes (through the relay, "kb poke SIDE VERB [X Y Z]") and the glass's (glass.py).

ft-screens' hand input and SteamVR's lasers decide hovers and presses, as on Frametop's screens;
this only puts the point on the panel. Forwarding turns the keyboard's own lasers off, so it's on
only while one is there: from the first poke until both sides' last one is IDLE seconds old, or the
last press lets go.
"""
import handle
import placement

IDLE = 0.6
STUCK = 3.0   # a hand's press heard nothing more of for this long is cancelled (it never types)
X_ZONE = (0.9, 0.11)   # the panel's X: right of this u, in this much of the case's top (its header, over the keys)
SIDES = ("left", "right")


def in_x(u, v, geometry):
    """Whether texture point (u, v) is on the panel's X: the case's top right corner."""
    if len(geometry) < 5 or None in geometry[3:5]:
        return False
    bottom, top = geometry[3:5]
    return u > X_ZONE[0] and top <= v < top + X_ZONE[1] * (bottom - top)


class Touch:
    def __init__(self, send, close=lambda: None):
        self.send = send          # Hosted.send
        self.close = close        # a tap on the panel's X
        self.forwarded = False
        self.last = {}            # side -> when it was last heard of
        self.pressed = set()
        self.drags = {}           # side -> handle.Drag: a press on the move handle
        self.on_x = set()         # sides whose press began on the panel's X

    def poke(self, now, words, geometry):
        """words: SIDE VERB [X Y Z], or SIDE scroll DX DY; geometry: (matrix, width, height[, case bottom in v, case
        top in v]) as last reported, or None."""
        if len(words) not in (2, 4, 5) or words[0] not in SIDES or geometry is None:
            return
        if words[1] == "scroll" and len(words) == 4:
            self.scroll(words[0], words[2:])
            return
        side, verb = words[0], words[1]
        drag = self.drags.get(side)
        if drag and (verb == "end" or now - drag.last >= STUCK):   # let go, or its up was lost
            del self.drags[side]
            drag = None
        if verb == "end":
            self.on_x.discard(side)
            if self.forwarded:
                self.send("pointer", hand=side, phase="cancel")
            self.pressed.discard(side)
            self.last[side] = now
            return
        if len(words) != 5:
            return
        try:
            point = [float(w) for w in words[2:]]
        except ValueError:
            return
        if drag:
            pose = drag.to(now, point)
            if pose:
                self.send("set_pose", matrix=pose)
            if verb == "up":
                del self.drags[side]
            return
        u, v = placement.touch(point, *geometry[:3])
        # Its X closes it here: Full Keyboard acts on its X (a hide, in hosted mode) only on its own
        # pointers' frames, and those get nothing while the glass takes every laser's press (the
        # dashboard's most of all: user, 2026-12-09).
        x = side not in self.pressed and in_x(u, v, geometry)
        if verb == "press":
            self.on_x.discard(side)
            if x:
                self.on_x.add(side)
        if side in self.on_x:
            if verb == "up":
                self.on_x.discard(side)
                if x:
                    self.close()
            return
        if side not in self.pressed and handle.in_zone(u, v, geometry[3] if len(geometry) > 3 else None):
            # The move handle: the keyboard's own line, so its pointer isn't forwarded there (it
            # hides the line while one is). A key's press that slides onto it stays the key's.
            if self.forwarded:
                self.send("pointer", hand=side, phase="cancel")
                self.last.pop(side, None)
                if not self.pressed and not self.last:
                    self.native()
            if verb == "press":
                self.drags[side] = handle.Drag(now, point, geometry[0])
            return
        if not self.forwarded:
            self.send("pointer_mode", mode="forwarded")
            self.forwarded = True
            self.pressed.clear()
        self.last[side] = now
        if side in self.pressed:   # (a held press's ray meets the panel's plane, past its edges too: the keys see its edge)
            u, v = min(max(u, 0.0), 1.0), min(max(v, 0.0), 1.0)
        where = {"u": round(u, 5), "v": round(v, 5)}
        if verb in ("hover", "move"):
            self.send("pointer", hand=side, phase="move", **where)
        elif verb == "press":
            self.send("pointer", hand=side, phase="move", **where)
            self.send("pointer", hand=side, phase="down", **where)
            self.pressed.add(side)
        elif verb == "up":
            self.send("pointer", hand=side, phase="up", **where)
            self.pressed.discard(side)
            # Each release hands the panel back to the keyboard's own pointers; the next poke
            # forwards again.
            if not self.pressed:
                self.native()

    def scroll(self, side, amounts):
        try:
            dx, dy = (float(a) for a in amounts)
        except ValueError:
            return
        if self.forwarded:
            self.send("pointer", hand=side, phase="scroll", dx=dx, dy=dy)

    def turn(self, now, words):
        """The pointer helper's two-hand turn ("kb turn ...", handle.Drag.turn) of a panel being
        dragged by its handle."""
        self.expire(now)
        drag = next(iter(self.drags.values()), None)   # (one panel: the first press's drag)
        pose = drag.turn(now, words) if drag else None
        if pose:
            self.send("set_pose", matrix=pose)

    def expire(self, now):
        """Handle drags heard nothing of for STUCK seconds (their up or end was lost) are over."""
        for side in [s for s, d in self.drags.items() if now - d.last >= STUCK]:
            del self.drags[side]

    def tick(self, now):
        self.expire(now)
        if not self.forwarded:
            return
        for side in sorted(self.pressed):
            if now - self.last.get(side, 0.0) >= STUCK:   # its up or end was lost
                self.send("pointer", hand=side, phase="cancel")
                self.pressed.discard(side)
        if not self.pressed and now - max(self.last.values(), default=0.0) >= IDLE:
            self.native()

    def native(self):
        if self.forwarded:
            self.send("pointer_mode", mode="native")
        self.forwarded = False
        self.pressed.clear()
        self.last.clear()

    def hidden(self):
        """The panel hid: nothing holds it, its handle neither."""
        self.native()
        self.drags.clear()
        self.on_x.clear()

    def reset(self):
        """The keyboard restarted: it begins with its own pointers."""
        self.drags.clear()
        self.on_x.clear()
        self.forwarded = False
        self.pressed.clear()
        self.last.clear()
