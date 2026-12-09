"""The words on each Frametop Settings page, for the search (settings/main.qml), without Qt.

A section's page is a `Component { id: ... }` in its area's pages file (sections.AREAS), named by
that file's page(name) function; a page made of a type with a file of its own beside it
(HandlesPage.qml, HandInteractions.qml) brings that file's words too. The words are the page's
string literals that read as text (labels, switches, hints, choices), not the keys, icon names
and ids beside them: so searching "steam" finds every page that says Steam somewhere (user,
2026-12-09: "if the setting text contains steam anywhere, searching steam would filter the left
bar"). Read from the QML when asked, so a page's words never go stale.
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


def words_of(text, folder, seen):
    """The readable strings in text, then those of the types it uses that have files in folder."""
    found = [r for kind, s in tokens(text) if kind == "str" for r in [readable(s)] if r]
    for typ in dict.fromkeys(re.findall(r"\b([A-Z]\w+)\s*\{", text)):
        path = os.path.join(folder, typ + ".qml")
        if path not in seen and os.path.isfile(path):
            seen.add(path)
            with open(path, encoding="utf-8") as f:
                found += words_of(f.read(), folder, seen)
    return found


@lru_cache(maxsize=None)
def page_text(area_folder, pages_file, name):
    """The readable strings on section `name`'s page, in order, each once."""
    folder = os.path.join(REPO, area_folder)
    with open(os.path.join(folder, pages_file), encoding="utf-8") as f:
        src = f.read()
    cid = page_ids(src).get(name)
    text = component(src, cid) if cid else ""
    return list(dict.fromkeys(words_of(text, folder, {os.path.join(folder, pages_file)})))
