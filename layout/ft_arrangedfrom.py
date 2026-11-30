"""Where the screens were last arranged from, as ft-screens keeps it (user, 2026-11-29: "Let's have
the displays be relative to head position at reset position and not require a steamvr room because
that is currently fairly unreliable from steamos").

An arrangement is saved relative to your head as it was when the screens were last arranged round
you (ft-layout's apply and its reset), not to where your head is as you press Save. ft-screens keeps
that place in the room ("arrangedfrom", screens/arrangedfrom.h) and carries it with the room's
panels through SteamVR's universe changes and a shared room's shift, so a save works the same in a
room and in a temporary universe: the screens are round it as you arranged them. Moving them by
hand since (one, or all with Move All Windows) is part of what's saved.

tell(): ft-layout arranged the screens round the head just now. saved_from(): what a save is
relative to. The file beside it (ft_layout.save_anchor) is Display Settings' preview's copy.
"""
import ft_layout as L


def tell(sock, eye, heading):
    """The screens were arranged round `eye`, facing `heading` (as ft-screens' "head" says a pose)."""
    try:
        sock.ask("arrangedfrom %.4f %.4f %.4f %.2f" % (*eye, heading))
    except L.NoAnswer:
        raise
    except RuntimeError as e:
        L.log(f"ft-screens didn't take where the screens were arranged from ({e})")  # an older one


def asked(sock):
    """(eye, heading) the screens were last arranged from, where that is in the room now. None
    when nothing was arranged since ft-screens started, or it's an older one."""
    try:
        f = sock.ask("arrangedfrom").split()
        return tuple(map(float, f[1:4])), float(f[4])
    except L.NoAnswer:
        raise
    except (RuntimeError, ValueError, IndexError):
        return None


def saved_from(sock):
    """(eye, heading) a save is relative to: where the screens were last arranged from, or with
    nothing arranged yet, your head now, which they count as arranged from after this."""
    frame = asked(sock)
    if frame is None:
        f = sock.ask("head").split()
        frame = tuple(map(float, f[1:4])), float(f[4])
        tell(sock, *frame)
    return frame
