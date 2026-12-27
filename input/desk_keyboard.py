"""The input relay's side of the desk keyboard (desk/, ft-deskkeys).

What it types and points comes as a host's lent keyboard and mouse do ("Host devices" in input-relay.py), under the
host id "desk". Besides those, ft-deskkeys says "deskhello OPEN" every second from its socket and hears
"deskrelay 1|0" back: whether a real keyboard is connected, when it stays away unless it's turned on by hand. While
it's open a text field opens no other keyboard. The desk_keyboard and desk_place actions are commands to it.

The relay owns one DeskKeyboard. No sockets of its own, so input/test/desk-keyboard-test.py runs it offline.
"""
SOCKET = "\0ft_deskkeys"
PATH_PREFIX = "host:desk:"   # its devices' paths in the relay
COMMANDS = {"desk_keyboard": b"toggle", "desk_place": b"place"}   # an action, and what it tells ft-deskkeys
NOT_RUNNING = b"notice 5 Desk keyboard isn't running|It runs with hand tracking: turn that on first"
LAPSE = 3.0   # seconds without a hello, and it's gone


def others(nodes):
    """The devices that aren't the desk keyboard's own."""
    return [n for n in nodes if not n.path.startswith(PATH_PREFIX)]


class DeskKeyboard:
    def __init__(self):
        self.until = 0.0
        self.said_open = False

    def open(self, now):
        return self.said_open and now < self.until

    def hello(self, is_open, now):
        """Its hello. True when it has just opened."""
        was = self.open(now)
        self.said_open, self.until = is_open, now + LAPSE
        return is_open and not was

    @staticmethod
    def answer(real_keyboards):
        return b"deskrelay 1" if real_keyboards else b"deskrelay 0"
