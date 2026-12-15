"""What a finger chord does when its button is mapped to a Frametop action (Frametop Settings' Hands
page; user, 2026-12-15), for the input relay's "vrbind" to the pointer helper.

frametop.conf:
  HANDS_MAPPED=both|frametop              outside games: the action and SteamVR's button, or the action only
  HANDS_MAPPED_GAMES=game|both|frametop   in a VR game: the game's button only, both, or the action only

A real controller's mapped button is always Frametop's alone, and in games only with the rules'
"controller_in_games". pointer/helper/mappedbuttons.h reads the words made here. Standard library only.
"""
MAPPED = "HANDS_MAPPED"
MAPPED_GAMES = "HANDS_MAPPED_GAMES"
CHOICES = {MAPPED: ("both", "frametop"), MAPPED_GAMES: ("game", "both", "frametop")}  # the first: the default


def choice(conf, key):
    """A setting's value in frametop.conf, or its default for one that isn't a choice."""
    value = str(conf.get(key, "")).strip().lower()
    return value if value in CHOICES[key] else CHOICES[key][0]


class Modes:
    """Both settings, as "vrbind" says them."""

    def __init__(self, conf):
        self.outside = choice(conf, MAPPED)
        self.games = choice(conf, MAPPED_GAMES)

    @property
    def in_games(self):
        return self.games != "game"

    def bind_words(self):
        words = ["+hands-only"] if self.outside == "frametop" else []
        if self.in_games:
            words.append("+hands-games" if self.games == "both" else "+hands-games-only")
        return words


def bind_word(button, controllers, hands):
    """A mapped button for "vrbind": bound for the real controllers, the hands, both or neither (None)."""
    if controllers and hands:
        return button
    return f"{button}@controllers" if controllers else f"{button}@hands" if hands else None
