"""oneeye: One-eyed mode, for someone who sees with one eye, or whose other eye doesn't look
where they do (blind, a prosthesis, a lazy eye).

GAZE_ONE_EYE in ~/.config/frametop.conf (One-eyed mode on Frametop Settings' Gaze page):
  off          both eyes (the default): the eye bias (GAZE_EYE) weighs them
  left, right  the gaze is that eye's alone, with either tracker. The other eye is never read: it
               takes no part in the calibration, the checks, the headset fit, our tracker's slip
               or the lessons.

The eye bias only leans (the favoured eye counts twice), and an eye the tracker loses drops out
by itself. Neither is enough here: a blind or prosthetic eye is still found, with a pupil that
doesn't follow the look, so it's fitted and mixed in, and its misses (over EyeWeights.STALE) are
taken for the headset having moved, so the bias never learns to leave it out.

Who reads it: ft-gazed (the gaze sent, the checks and the fit check), and ft-eyes at its start
(which eye it tracks and calibrates: ft-gazed restarts it when the setting changes).

SteamVR's Track Dominant Eye Only (gazecal.tracked_eye) is a setting of SteamVR's own tracker.
Frametop still follows it when One-eyed mode is off. With One-eyed mode on, Frametop's eye wins,
and the two naming different eyes is a problem to say (conflict): SteamVR's tracker then reads
nothing for the eye Frametop goes by, and our tracker's blinks come from SteamVR's openness.

Eyes are numbered as ft-gaze and ft-gazed number them: 0 left, 1 right. ft-eyes numbers its
cameras the other way round (0 right, 1 left), so it goes by the name (SIDES).
"""

SIDES = ("left", "right")
SETTINGS = ("off",) + SIDES
KEY = "GAZE_ONE_EYE"
FRAMETOP, STEAMVR = "frametop", "steamvr"


def setting(conf):
    """GAZE_ONE_EYE from a read frametop.conf ({NAME: value}): "off", "left" or "right"."""
    v = conf.get(KEY, "off")
    return v if v in SETTINGS else "off"


def choose(ours, steamvr):
    """(eye, by): the one eye the gaze goes by (0 left, 1 right) and who said so (FRAMETOP or
    STEAMVR), or (None, None) for both eyes. `ours` is setting()'s; `steamvr` the eye SteamVR's
    tracker follows alone (gazecal.tracked_eye), or None."""
    if ours in SIDES:
        return SIDES.index(ours), FRAMETOP
    if steamvr is not None:
        return steamvr, STEAMVR
    return None, None


def left_out(eye, by, own):
    """The eye that never counts (0 left, 1 right), or None. With SteamVR's setting alone, our
    own tracker (`own`) still sees and uses both eyes: only SteamVR's tracker ignores one."""
    if eye is None or (own and by != FRAMETOP):
        return None
    return 1 - eye


def conflict(eye, by, steamvr):
    """One-eyed mode and SteamVR's Track Dominant Eye Only name different eyes."""
    return by == FRAMETOP and steamvr is not None and steamvr != eye


def says(eye, by):
    """The log line for a change of (eye, by)."""
    if eye is None:
        return "both eyes again"
    if by == FRAMETOP:
        return f"One-eyed mode: the gaze is your {SIDES[eye]} eye's alone"
    return f"SteamVR tracks the {SIDES[eye]} eye only (Track Dominant Eye Only): going by that eye"
