"""Frametop Settings' looks for the drawn hands (Appearance, "Look"): ghost, solid, quest and the
twelve glove looks (HANDS_VIEW_STYLE; screens/handstyle.h, screens/handgloves.h), each a card with
a picture, so every one shows without opening a list. (They were a drop-down of fifteen, whose
last five, Neon to Ninja, were below what it showed at once: user, 2026-12-08, "he says he added
12 ... but I only saw 10".)

A look's picture is the hand model it would be drawn on, in that look (`ft-handview --thumb`),
kept in the cache folder until ft-handview or the model's file changes. Two cases have no glove
to show, and the page says so:

- your real hands from the cameras (HANDS_VIEW_MODEL=camera) have no look. Picking one goes back
  to the hand model drawn before (HANDS_VIEW_MODEL_DRAWN, which input-settings/camera_hands.py's
  switch keeps too), in that look;
- the robot and the tubes keep the ghost look under a glove look (handgloves.h).

Plain functions for the settings and the pictures' files, and HandLooks, the page's object
("backend.looks"), which reads and writes frametop.conf, talks to ft-handview and draws pictures
only through what ft_avatar_settings' Backend hands it.
"""
import os

from PySide6.QtCore import Property, QObject, QUrl, Signal, Slot

import hand_models

STYLE_KEY = "HANDS_VIEW_STYLE"
MODEL_KEY = "HANDS_VIEW_MODEL"
DRAWN_KEY = "HANDS_VIEW_MODEL_DRAWN"
CAMERA = "camera"
DEFAULT = "quest"                  # the look when the settings name none, or one that's gone
PLAIN = ("ghost", "solid", "quest")
NO_GLOVE = ("robot", "capsules")   # built in code: a glove look leaves them in the ghost look


def names():
    return [name for name, _ in hand_models.STYLES]


def style(conf):
    """The look the settings name, or DEFAULT."""
    name = conf.get(STYLE_KEY, "")
    return name if name in names() else DEFAULT


def is_glove(name):
    return name in names() and name not in PLAIN


def drawn_model(conf, listed):
    """The hand model a look is drawn on: the one chosen, or with your real hands showing the one
    drawn before them. `listed`: (name, kind) pairs, as ft-handview listed them."""
    known = {name for name, _ in listed}
    name = conf.get(MODEL_KEY, "") or hand_models.DEFAULT
    if name == CAMERA:
        name = conf.get(DRAWN_KEY, "")
    return name if name in known and name != CAMERA else hand_models.DEFAULT


def note(conf, listed):
    """What the page says under the looks, or "": why a look doesn't show as its card does."""
    model = drawn_model(conf, listed)
    title = hand_models.TITLES.get(model, model)
    if conf.get(MODEL_KEY, "") == CAMERA:
        return ("Your real hands are showing, and they have no look. Picking one switches to the drawn "
                f"hands ({title}); Real-hand passthrough on the Hands page brings your own back.")
    if model in NO_GLOVE and is_glove(style(conf)):
        return f"{title} keeps the Ghost look under a glove. Pick another hand model to wear this one."
    return ""


def picture_name(look, model):
    """What a look's picture on a model is filed under (hand_models.stale_thumbs' NAME)."""
    return f"{look}-{model}"


def picture_path(cache, look, model, kind, models_folder):
    stamp = hand_models.stamp(model, kind, models_folder)
    return os.path.join(cache, f"{picture_name(look, model)}-{stamp}.png")


class HandLooks(QObject):
    """The page's looks. read_conf() reads frametop.conf, put(key, value, command) writes a setting
    and tells ft-handview (False: it couldn't be written), listed() gives the (name, kind) models,
    picture(argv, env, cache, name, path) queues a program that draws a picture, and can_draw()
    says whether ft-handview is there to draw one (it has listed its models)."""
    changed = Signal()

    def __init__(self, read_conf, put, listed, picture, can_draw, cache, folder, parent=None):
        super().__init__(parent)
        self._read_conf, self._put, self._listed, self._picture = read_conf, put, listed, picture
        self._can_draw = can_draw
        self._cache, self._folder = cache, folder
        self._asked = set()   # pictures already queued, so a change on the page doesn't queue them again

    def _model(self):
        listed = self._listed()
        model = drawn_model(self._read_conf(), listed)
        return model, dict(listed).get(model, "bundled")

    @Property("QVariantList", notify=changed)
    def items(self):
        """One {value, text, thumb, current} per look, in the list's order."""
        current = style(self._read_conf())
        model, kind = self._model()
        out = []
        for name, text in hand_models.STYLES:
            path = picture_path(self._cache, name, model, kind, self._folder)
            out.append({"value": name, "text": text, "current": name == current,
                        "thumb": QUrl.fromLocalFile(path).toString() if os.path.exists(path) else ""})
        return out

    @Property(str, notify=changed)
    def note(self):
        return note(self._read_conf(), self._listed())

    @Slot(str)
    def pick(self, name):
        """Wear a look. With your real hands showing, the drawn hands come back in it."""
        if name not in names():
            return
        conf = self._read_conf()
        if name != style(conf) and not self._put(STYLE_KEY, name, f"style {name}"):
            return
        if conf.get(MODEL_KEY, "") == CAMERA:
            model = drawn_model(conf, self._listed())
            self._put(MODEL_KEY, model, f"model {model}")

    @Slot()
    def draw(self):
        """Queue the pictures the page lacks for the model the looks are drawn on, and say the looks
        may have changed (the model, a look, a picture that is ready)."""
        model, kind = self._model()
        for name in names() if self._can_draw() else ():
            path = picture_path(self._cache, name, model, kind, self._folder)
            if path in self._asked or os.path.exists(path):
                continue
            self._asked.add(path)
            env = {"FT_AVATARS_DIR": self._folder, "FT_HANDS_VIEW_MODEL": model, "FT_HANDS_VIEW_STYLE": name}
            self._picture([hand_models.HANDVIEW, "--thumb", path, "--res", str(hand_models.THUMB_PX)], env,
                          self._cache, picture_name(name, model), path)
        self.changed.emit()
