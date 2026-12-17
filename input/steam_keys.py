"""Steam Input's names for keys and mouse buttons, as its layouts bind them ("key_press LEFT_SHIFT",
"mouse_button RIGHT"), and the Linux key codes they are.

The names are Steam's own, seen in the layouts it ships (controller_base) and saves, and the rest of
the keyboard named the same way. Pure. Users: steam_layout.py.
"""
from types import MappingProxyType

_LETTERS = {ch: code for row, first in (("QWERTYUIOP", 16), ("ASDFGHJKL", 30), ("ZXCVBNM", 44))
            for code, ch in enumerate(row, first)}
_DIGITS = {str((i + 1) % 10): 2 + i for i in range(10)}
_F = {f"F{i + 1}": 59 + i for i in range(10)} | {"F11": 87, "F12": 88} | {f"F{i + 13}": 183 + i for i in range(12)}

KEYS = MappingProxyType({
    **_LETTERS, **_DIGITS, **_F,
    "ESCAPE": 1, "DASH": 12, "EQUALS": 13, "BACKSPACE": 14, "TAB": 15, "LEFT_BRACKET": 26,
    "RIGHT_BRACKET": 27, "RETURN": 28, "ENTER": 28, "LEFT_CONTROL": 29, "SEMICOLON": 39,
    "SINGLE_QUOTE": 40, "BACKTICK": 41, "LEFT_SHIFT": 42, "BACKSLASH": 43, "COMMA": 51, "PERIOD": 52,
    "FORWARD_SLASH": 53, "RIGHT_SHIFT": 54, "KEYPAD_MULTIPLY": 55, "LEFT_ALT": 56, "SPACE": 57,
    "CAPSLOCK": 58, "NUM_LOCK": 69, "SCROLL_LOCK": 70, "KEYPAD_7": 71, "KEYPAD_8": 72, "KEYPAD_9": 73,
    "KEYPAD_DASH": 74, "KEYPAD_4": 75, "KEYPAD_5": 76, "KEYPAD_6": 77, "KEYPAD_PLUS": 78, "KEYPAD_1": 79,
    "KEYPAD_2": 80, "KEYPAD_3": 81, "KEYPAD_0": 82, "KEYPAD_PERIOD": 83, "KEYPAD_ENTER": 96,
    "RIGHT_CONTROL": 97, "KEYPAD_FORWARD_SLASH": 98, "PRINTSCREEN": 99, "RIGHT_ALT": 100, "HOME": 102,
    "UP_ARROW": 103, "PAGE_UP": 104, "LEFT_ARROW": 105, "RIGHT_ARROW": 106, "END": 107,
    "DOWN_ARROW": 108, "PAGE_DOWN": 109, "INSERT": 110, "DELETE": 111, "MUTE": 113, "VOLUME_DOWN": 114,
    "VOLUME_UP": 115, "PAUSE": 119, "LEFT_WINDOWS": 125, "RIGHT_WINDOWS": 126, "APPLICATION": 127,
    "NEXT_TRACK": 163, "PLAY": 164, "PREV_TRACK": 165, "STOP": 166,
})

# Steam's mouse buttons and the Frametop actions that click them (ft_input_actions.ACTION_LABELS).
# (No FORWARD: Frametop's pointer has no such click.)
MOUSE_BUTTONS = MappingProxyType({"LEFT": "left", "RIGHT": "right", "MIDDLE": "middle", "BACK": "back"})

# Steam's wheel: notches up (a mouse wheel's REL_WHEEL), and sideways for the tilts.
WHEEL = MappingProxyType({"SCROLL_UP": (1, 0), "SCROLL_DOWN": (-1, 0), "SCROLL_LEFT": (0, -1),
                          "SCROLL_RIGHT": (0, 1)})

# Steam's controller actions that mean something on the Frametop desktop, as Frametop actions.
# CHANGE_PRESET (action sets) is steam_layout's own.
CONTROLLER_ACTIONS = MappingProxyType({"SHOW_KEYBOARD": "keyboard_toggle"})
