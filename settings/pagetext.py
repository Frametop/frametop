"""The words on each Frametop Settings page, for the search (settings/main.qml), without Qt.

A section's page is a `Component { id: ... }` in its area's pages file (sections.AREAS), named by
that file's page(name) function; a page made of a type with a file of its own beside it
(HandlesPage.qml, HandInteractions.qml) brings that file's words too. The words are what the page shows as it opens: its objects' strings that read as text (labels,
switches, hints, radio choices), not the keys, icon names and ids beside them, and nothing hidden
then: a status or error line, help behind More, a closed group's rows, a tooltip, a dialog, a
drop-down's other choices (user, 2026-12-09: "let's not have it search hidden text"). So searching
"steam" finds every page that says Steam where you can see it. Read from the QML when asked, so a
page's words never go stale.
"""
import os
import re
from functools import lru_cache

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)


def tokens(src):
    """The QML's string literals and braces, in order, as ("str", text) and ("{" or "}", pos):
    comments skipped, and a brace inside a string or comment isn't one."""
    out, i, n = [], 0, len(src)
    while i < n:
        c = src[i]
        if src.startswith("//", i):
            i = src.find("\n", i)
            i = n if i < 0 else i
        elif src.startswith("/*", i):
            i = src.find("*/", i + 2)
            i = n if i < 0 else i + 2
        elif c in "\"'`":
            j, buf = i + 1, []
            while j < n and src[j] != c:
                if src[j] == "\\" and j + 1 < n:
                    buf.append(src[j + 1])
                    j += 2
                    continue
                buf.append(src[j])
                j += 1
            out.append(("str", "".join(buf)))
            i = j + 1
        elif c in "{}":
            out.append((c, i))
            i += 1
        else:
            i += 1
    return out


def block(src, start):
    """The text from `start` (at or before a `{`) to the brace that closes it."""
    depth = 0
    for kind, pos in tokens(src[start:]):
        if kind == "{":
            depth += 1
        elif kind == "}":
            depth -= 1
            if depth == 0:
                return src[start:start + pos + 1]
    return src[start:]


# Strings that are names, not text: lowercase keys and ids ("view-visible", "steam", "dash_tile"),
# property names (steamKeyboardHint), constants (DASH_TILE_AT_BAR), colours, paths and URLs.
_NAME = re.compile(r"^([a-z0-9_.:/\-]+|[a-z]\w*[A-Z]\w*|[A-Z0-9_]+|#[0-9a-fA-F]+|\w+://\S*|[./~]\S*)$")


def readable(s):
    s = " ".join(s.split())
    return s if re.search(r"[A-Za-z]{2}", s) and not _NAME.match(s) else ""


def page_ids(src):
    """{section name: page component id} from the file's page(name) function."""
    i = src.find("function page(name)")
    if i < 0:
        return {}
    body = block(src, src.find("{", i))
    pairs = dict(re.findall(r'"?([\w-]+)"?\s*:\s*(\w+Page)\b', body))
    pairs.update(re.findall(r'name\s*===\s*"([\w-]+)"\s*\?\s*(\w+)', body))
    return pairs


def component(src, cid):
    """The `Component { id: cid ... }` holding the page, or ""."""
    m = re.search(rf"\bid:\s*{re.escape(cid)}\b", src)
    if not m:
        return ""
    start = src.rfind("Component", 0, m.start())
    return block(src, src.find("{", start)) if start >= 0 else ""


# Objects whose text doesn't show on the page as it opens: messages that come and go, help behind
# a button, and what opens over the page (user, 2026-12-09: searching steam found "a bunch of pages
# that don't have any steam text, let's not have it search hidden text").
HIDDEN = {"InlineMessage", "PlaceholderMessage", "HelpFooter", "ToolTip", "Dialog", "PromptDialog",
          "OverlaySheet", "FileDialog", "MessageDialog", "Menu", "Popup", "Drawer", "Component"}
# Properties whose strings aren't text on the page (shown on hover, said to a screen reader, or a
# file, an icon or an object's name).
NOT_TEXT = {"ToolTip.text", "Controls.ToolTip.text", "QQC2.ToolTip.text", "Accessible.name",
            "Accessible.description", "icon.name", "icon.source", "source", "objectName", "id", "tooltip"}
# A `visible:` that hides its object only now and then (a setting shown in some modes, a host's own
# rows) keeps its text: most of the time it shows. These conditions hide it until something comes or
# you open it, so its text doesn't count: a group that's closed (Disclosure's expanded), a status, an
# error or a problem, something busy, a list's empty state, or something that isn't running.
_TRANSIENT = re.compile(r"\.expanded\b|\b\w*(error|problem|busy|finding|note|warning|working|failed|conflict|missing|stale|Code|code)\b"
                        r"|^text\s*!==|\blength\s*===\s*0|count\s*===\s*0|!\s*[\w.]*(Running|running|ready|connected|existing)\b"
                        r"|^false$")
# A string that reads as a status, said while something loads, fails or isn't there (a text bound to
# a state: `running ? "On" : "Not running (starts with SteamVR)"`), not a setting.
_STATUS = re.compile(r"^(Loading|Checking|Connecting|Looking for|Searching|Waiting|Couldn't|Could not|Can't|"
                     r"Cannot|Failed|Error|Not running|Not reading|Not found)\b|\b(isn't|is not|aren't) (running|"
                     r"responding|installed|reachable)\b", re.I)
_CONT_AFTER = {"+", "-", "*", "/", "?", ":", "||", "&&", ",", "(", "[", "{", "=", "==", "===", "!=",
               "!==", "<", ">", "<=", ">=", "!", "=>", "."}
_CONT_BEFORE = {"+", "-", "*", "/", "?", ":", "||", "&&", ".", ")", "]", "}"}


def lex(src):
    """The QML as (kind, value) tokens: "str", "id" (a dotted name), "nl", or "p" (punctuation)."""
    out, i, n = [], 0, len(src)
    while i < n:
        c = src[i]
        if src.startswith("//", i):
            i = src.find("\n", i)
            i = n if i < 0 else i
        elif src.startswith("/*", i):
            i = src.find("*/", i + 2)
            i = n if i < 0 else i + 2
        elif c == "\n":
            out.append(("nl", ""))
            i += 1
        elif c.isspace():
            i += 1
        elif c in "\"'`":
            j, buf = i + 1, []
            while j < n and src[j] != c:
                if src[j] == "\\" and j + 1 < n:
                    buf.append(src[j + 1])
                    j += 2
                    continue
                buf.append(src[j])
                j += 1
            out.append(("str", "".join(buf)))
            i = j + 1
        elif c.isalpha() or c == "_":
            m = re.compile(r"[A-Za-z_]\w*(\.[A-Za-z_]\w*)*").match(src, i)
            out.append(("id", m.group()))
            i = m.end()
        else:
            m = re.compile(r"===|!==|==|!=|<=|>=|&&|\|\||=>|.", re.S).match(src, i)
            out.append(("p", m.group()))
            i = m.end()
    return out


class _Reader:
    """Reads a QML object's body: the text its visible parts show (see HIDDEN, NOT_TEXT, visible)."""

    def __init__(self, toks, folder, seen):
        self.t, self.i, self.folder, self.seen = toks, 0, folder, seen

    def peek(self, k=0):
        j = self.i + k
        return self.t[j] if j < len(self.t) else ("eof", "")

    def skip_nl(self):
        while self.peek()[0] == "nl" or self.peek() == ("p", ";"):
            self.i += 1

    def skip_block(self):
        """Past the balanced {...}, (...) or [...] starting here."""
        depth = 0
        while self.peek()[0] != "eof":
            kind, v = self.peek()
            self.i += 1
            if kind == "p" and v in "{([":
                depth += 1
            elif kind == "p" and v in "})]":
                depth -= 1
                if depth == 0:
                    return

    def expression(self):
        """The tokens of a property's value, to the end of its statement."""
        out, depth = [], 0
        while True:
            kind, v = self.peek()
            if kind == "eof" or (depth == 0 and kind == "p" and v in "})]"):
                return out
            if depth == 0 and (kind == "nl" or v == ";"):
                last = out[-1] if out else ("p", ":")
                k = 1
                while self.peek(k)[0] == "nl":
                    k += 1
                nxt = self.peek(k)
                if not out or (last[0] == "p" and last[1] in _CONT_AFTER) or (nxt[0] == "p" and nxt[1] in _CONT_BEFORE):
                    self.i += 1
                    continue
                return out
            if kind == "p" and v in "{([":
                depth += 1
            elif kind == "p" and v in "})]":
                depth -= 1
            out.append((kind, v))
            self.i += 1

    def child(self, typ):
        """The object starting at its "{": its text when it shows, else none."""
        self.i += 1
        text, shown = self.body(typ)
        if self.peek() == ("p", "}"):
            self.i += 1
        short = typ.rsplit(".", 1)[-1]
        if not shown or short in HIDDEN:
            return []
        path = os.path.join(self.folder, short + ".qml")
        if path not in self.seen and os.path.isfile(path):   # a type with a file of its own: its text
            self.seen.add(path)
            with open(path, encoding="utf-8") as f:
                text = text + words(f.read(), self.folder, self.seen)
            self.seen.discard(path)
        return text

    def body(self, typ=""):
        """(text, shown) of an object of type typ's body, up to its closing "}" (not taken)."""
        text, shown = [], True
        while True:
            self.skip_nl()
            kind, v = self.peek()
            if kind == "eof" or (kind == "p" and v == "}"):
                return text, shown
            if kind == "id" and v in ("function", "component", "enum"):
                while self.peek()[0] != "eof" and self.peek() != ("p", "{"):
                    self.i += 1
                self.skip_block()
                continue
            if kind == "id" and self.peek(1) == ("p", "{"):
                self.i += 1
                text += self.child(v)
                continue
            if kind == "id" and v == "on" or (kind == "id" and self.peek(1)[0] == "id" and self.peek(2) == ("p", "{")):
                # Behavior on x { ... }, NumberAnimation on y { ... }
                while self.peek()[0] != "eof" and self.peek() != ("p", "{"):
                    self.i += 1
                self.skip_block()
                continue
            # A statement: `name: value`, a declaration (property, signal, required), or an import.
            head = []
            while self.peek()[0] not in ("nl", "eof") and self.peek() != ("p", ":") and self.peek() != ("p", "}") \
                    and self.peek() != ("p", ";"):
                head.append(self.peek())
                self.i += 1
            if self.peek() != ("p", ":"):
                if head and head[-1] == ("p", "{"):   # an odd head ending in a block (rare): past it
                    self.i -= 1
                    self.skip_block()
                continue
            self.i += 1
            name = head[-1][1] if head and head[-1][0] == "id" else ""
            declared = any(h == ("id", "property") for h in head)
            if self.peek()[0] == "id" and self.peek()[1].rsplit(".", 1)[-1][:1].isupper() and self.peek(1) == ("p", "{"):
                typ = self.peek()[1]
                self.i += 1
                text += self.child(typ)   # contentItem: Label { ... }, footer: Ft.HelpFooter { ... }
                continue
            value = self.expression()
            if name == "visible":
                shown = not _TRANSIENT.search(" ".join(v for _, v in value).replace(" . ", "."))
            elif name == "model" and typ.endswith("ComboBox"):
                pass   # a drop-down's choices: only the one chosen shows
            elif name and not name.split(".")[-1].startswith("on") and name not in NOT_TEXT and not declared:
                text += [r for k, s in value if k == "str" for r in [readable(s)] if r and not _STATUS.search(r)]


def words(src, folder, seen):
    """The text the QML shows as it opens: its objects' strings, but none of a hidden object's
    (HIDDEN, or a `visible:` that isn't just true: a status line, a group that's closed)."""
    r = _Reader(lex(src), folder, seen)
    text = []
    while r.peek()[0] != "eof":
        more, _ = r.body()
        text += more
        if r.peek() == ("p", "}"):
            r.i += 1
    return text


@lru_cache(maxsize=None)
def page_text(area_folder, pages_file, name):
    """The readable strings on section `name`'s page, in order, each once."""
    folder = os.path.join(REPO, area_folder)
    with open(os.path.join(folder, pages_file), encoding="utf-8") as f:
        src = f.read()
    cid = page_ids(src).get(name)
    text = component(src, cid) if cid else ""
    # (the page's Component: its one object, read as if it were the file's root)
    text = text[text.find("{") + 1:text.rfind("}")] if text else ""
    return list(dict.fromkeys(words(text, folder, {os.path.join(folder, pages_file)})))
