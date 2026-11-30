"""Where the screens were last arranged from, as ft-screens keeps it (user, 2026-11-29: "Let's have
the displays be relative to head position at reset position and not require a steamvr room because
that is currently fairly unreliable from steamos").

An arrangement is saved relative to your head as it was when the screens were last arranged round
you (ft-layout's apply and its reset), not to where your head is as you press Save. ft-screens keeps
that place in the room ("arrangedfrom", screens/arrangedfrom.h) and carries it with the room's
panels through SteamVR's universe changes and a shared room's shift, so a save works the same in a
room and in a temporary universe: the screens are round it as you arranged them. Moving them by
hand since (one, or all with Move All Windows) is part of what's saved.

ft-screens' reset sets it itself, in the command that moves the panels. tell(): ft-layout placed
the first screen round this head (its apply), or is saving with nothing arranged yet.
saved_from(): what a save is relative to. The file beside it (ft_layout.save_anchor) is Display
Settings' preview's copy.

Each takes the socket to ask (its `ask` raises RuntimeError for a refusal, and its own kind of
RuntimeError, ft_layout's NoAnswer, for no answer at all: that one is raised on).
"""


def _pose(reply):
    """(eye, heading) of an "ok X Y Z YAW ..." reply ("head", "arrangedfrom")."""
    f = reply.split()
    return tuple(map(float, f[1:4])), float(f[4])


def tell(sock, eye, heading, log):
    """The screens are arranged round `eye`, facing `heading` (as ft-screens' "head" says a pose).
    One that doesn't take it (from before the command, or a value it refuses) keeps none: a save
    then counts from the head as it is saved."""
    try:
        sock.ask("arrangedfrom %.4f %.4f %.4f %.2f" % (*eye, heading))
    except RuntimeError as e:
        if type(e) is not RuntimeError:
            raise
        log(f"ft-screens didn't take where the screens were arranged from ({e})")


def asked(sock):
    """(eye, heading) the screens were last arranged from, where that is in the room now. None
    when nothing was arranged since ft-screens started, or it's one from before the command."""
    try:
        return _pose(sock.ask("arrangedfrom"))
    except RuntimeError as e:
        if type(e) is not RuntimeError:
            raise
    except (ValueError, IndexError):
        pass
    return None


def saved_from(sock, log):
    """(eye, heading) a save is relative to: where the screens were last arranged from, or with
    nothing arranged yet, your head now, which they count as arranged from after this.

    That head is told as soon as it is read, before the save asks anything else: a universe change
    between the two would leave it in the old one's coordinates and of the new one, and every later
    save off by the jump. So a save that fails after this still leaves it told, which costs
    nothing: with nothing arranged, that head is as good a place to count from as the next."""
    frame = asked(sock)
    if frame is None:
        frame = _pose(sock.ask("head"))
        tell(sock, *frame, log)
    return frame
