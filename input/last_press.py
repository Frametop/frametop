"""What the wearer pressed last: a real mouse or keyboard, or a hand, a controller or the gaze.

Frametop's keyboard goes by it: a text field opens it for someone pointing with their hands, and
leaves it shut for someone at a real mouse and keyboard (input-relay.py, text_field)."""

PANEL_WAIT = 0.5  # s; a press on a panel this soon after a real button's is that button's (the 3D mouse)
STEAM_WAIT = 2.0  # s; Steam's ask for a keyboard this soon after a real press is for that press


class LastPress:
    def __init__(self):
        self.by_hand = False
        self.real_at = float("-inf")

    def real(self, now):
        """A key or button of a real keyboard or mouse went down."""
        self.by_hand, self.real_at = False, now

    def hand(self):
        """A hand, a controller or the gaze pressed."""
        self.by_hand, self.real_at = True, float("-inf")

    def panel(self, now):
        """ft-screens: something pressed on a panel. A hand, unless a real button just went down."""
        if now - self.real_at > PANEL_WAIT:
            self.hand()

    def hand_on_steam(self, now):
        """Whether a press on Steam's own panels was a hand's: nobody says, so it was one unless
        something real was pressed just now."""
        return now - self.real_at > STEAM_WAIT
