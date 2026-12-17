"""Steam's text KeyValues files (.vdf), as Steam Input writes its controller layouts.

A file is "key" "value" pairs and "key" { ... } blocks, where a key may come more than once (a
layout has many "group" blocks, an activator many "binding" lines), so a block is a list of
(key, value) pairs, a value a string or another such list. Read only: Frametop never writes Steam's
files. Pure and standard library only. Users: steam_layout.py.
"""
import re

_TOKEN = re.compile(r'"((?:[^"\\]|\\.)*)"|([{}])|//[^\n]*|([^\s{}"]+)')


def parse(text):
    """The file's top level as [(key, value), ...]. A block that never closes ends with the text;
    a key with nothing after it is dropped."""
    stack, key = [[]], None
    for m in _TOKEN.finditer(text):
        quoted, brace, bare = m.groups()
        if brace == "{":
            block = []
            stack[-1].append((key if key is not None else "", block))
            stack.append(block)
            key = None
        elif brace == "}":
            if len(stack) > 1:
                stack.pop()
            key = None
        elif quoted is not None or bare is not None:
            word = quoted.replace('\\"', '"').replace("\\\\", "\\") if quoted is not None else bare
            if key is None:
                key = word
            else:
                stack[-1].append((key, word))
                key = None
    return stack[0]


def get(block, key, default=None):
    """The first value under key (case ignored, as Steam does), or default."""
    key = key.lower()
    for k, v in block:
        if k.lower() == key:
            return v
    return default


def every(block, key):
    """Every value under key, in order (case ignored)."""
    key = key.lower()
    return [v for k, v in block if k.lower() == key]


def blocks(block):
    """The (key, block) pairs that are blocks, keys lowered."""
    return [(k.lower(), v) for k, v in block if isinstance(v, list)]


def strings(block):
    """The (key, string) pairs that are strings, keys lowered."""
    return {k.lower(): v for k, v in block if isinstance(v, str)}
