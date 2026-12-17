"""The move handle under Full Keyboard's panel, for Frametop's pointers. Pure math, no OpenVR.

Full Keyboard draws a move line under its case, but only its own lasers can drag it: a forwarded
pointer can't (its hosted protocol leaves moving to the shell, with set_pose). The 3D mouse and
hand rays reach the panel only as forwarded pointers, so the panel couldn't be moved (user,
2026-11-21: "I also can't drag it, it needs to have a drag toggle underneath it"). So a press on the
strip under the case, in the middle where the line is, drags the panel here instead.

A laser carries it as a desktop panel's grab bar does (screens' carry; user, 2026-12-17: "we can
only move it on the X and Y axis. We can't move it around ourselves"): the point it took stays on
the laser, as far along it as at the press, and the panel turns about the vertical as the laser
does, so it keeps facing you as you swing it round. Bring the hand in or push it out and it comes
nearer or goes farther; the wheel pushes it out or pulls it in (push). The glass says where each
laser comes from (keyboard/glass/glass.h, LaserOrigin). A fingertip, which has no laser, moves it
by how far it has gone since the press, in all three directions.

The other hand's pinch held meanwhile turns it (Drag.turn); the carry then goes on from there.
"""
import math

ZONE_U = (0.25, 0.75)   # the strip's middle, around the line
PUSH_STEP = 0.08        # a wheel notch moves it this share of its distance out or in (screens' Push)
NEAREST, FARTHEST = 0.3, 10.0   # metres from where the laser starts


def in_zone(u, v, case_bottom):
    """Whether texture point (u, v) is on the handle: under the case (whose bottom edge is
    case_bottom, in v) and within the panel."""
    return case_bottom is not None and ZONE_U[0] <= u <= ZONE_U[1] and case_bottom < v <= 1.0


def _sub(a, b):
    return [a[i] - b[i] for i in range(3)]


def _yaw(v):
    """A direction's heading about the vertical (y up)."""
    return math.atan2(v[0], v[2])


class Drag:
    def __init__(self, now, point, matrix, origin=None):
        """point: where it was pressed; matrix: the panel's pose (3x4 rows); origin: where the
        laser comes from (None: a fingertip's)."""
        self.ray = origin is not None
        self.pose = [list(row) for row in matrix]   # where it last put the panel
        self.last = now   # when it was last heard of
        self.turn_from = None   # the pose when a two-hand turn began, while one is on
        self._take(point, origin)

    def _take(self, point, origin):
        """The drag goes on from the panel as it is (self.pose), held at point."""
        self.matrix = [list(row) for row in self.pose]
        self.start = list(point)
        self.origin = list(origin) if origin is not None else None
        if self.ray:
            m = self.matrix
            rel = [point[r] - m[r][3] for r in range(3)]
            self.grab = [sum(m[r][c] * rel[r] for r in range(3)) for c in range(3)]   # in the panel's own axes
            ray = _sub(point, origin)
            self.dist = min(max(math.sqrt(sum(x * x for x in ray)), NEAREST), FARTHEST)
            self.yaw0 = _yaw(ray)
            self.dir = [x / (math.sqrt(sum(y * y for y in ray)) or 1.0) for x in ray]

    def _place(self):
        """The pose with the grab point on the laser, dist along it, turned as the laser has."""
        a = _yaw(self.dir) - self.yaw0
        c, s = math.cos(a), math.sin(a)
        turn = [[c, 0.0, s], [0.0, 1.0, 0.0], [-s, 0.0, c]]
        rot = [[sum(turn[r][k] * self.matrix[k][col] for k in range(3)) for col in range(3)] for r in range(3)]
        at = [self.origin[r] + self.dir[r] * self.dist for r in range(3)]
        self.pose = [rot[r] + [at[r] - sum(rot[r][k] * self.grab[k] for k in range(3))] for r in range(3)]
        return self.pose

    def to(self, now, point, origin=None):
        """The panel's pose for a point (and its laser's origin) now; None while a two-hand turn
        places it, or for a laser's point that doesn't say where it comes from."""
        self.last = now
        if self.turn_from is not None:
            return None
        if self.start is None:   # the first since a turn: the drag goes on from here
            if self.ray and origin is None:
                return None
            self._take(point, origin)
        if not self.ray:
            m = [list(row) for row in self.matrix]
            for r in range(3):
                m[r][3] += point[r] - self.start[r]
            self.pose = m
            return m
        if origin is None:
            return None
        ray = _sub(point, origin)
        n = math.sqrt(sum(x * x for x in ray))
        if n < 1e-6:
            return None
        self.origin, self.dir = list(origin), [x / n for x in ray]
        return self._place()

    def push(self, now, notches):
        """The wheel during a laser's carry: + farther along the laser, - nearer. The pose to set, or None."""
        self.last = now
        if not self.ray or self.turn_from is not None or self.start is None:
            return None
        self.dist = min(max(self.dist * (1 + PUSH_STEP * notches), NEAREST), FARTHEST)
        return self._place()

    def turn(self, now, words):
        """The pointer helper's two-hand turn (pointer/helper/twohand.h): "begin", "move" and twelve
        numbers (rows of the turn R since the begin, the move t in the last column), "end". The panel
        turns about its own centre by R and moves by t. The pose to set, or None. After it the drag
        goes on from the turned panel, from the next point."""
        self.last = now
        if words == ["begin"]:
            self.turn_from = self.pose
        elif words == ["end"]:
            if self.turn_from is not None:
                self.matrix, self.start, self.turn_from = self.pose, None, None
        elif self.turn_from is not None and len(words) == 13 and words[0] == "move":
            try:
                mv = [[float(w) for w in words[1 + 4 * r:5 + 4 * r]] for r in range(3)]
            except ValueError:
                return None
            f = self.turn_from
            self.pose = [[sum(mv[r][k] * f[k][c] for k in range(3)) for c in range(3)] + [f[r][3] + mv[r][3]]
                         for r in range(3)]
            return self.pose
        return None
