#!/usr/bin/env python3
"""Makes words_en.txt, the surface keyboard's autocorrect list, from SymSpell's English frequency dictionary.

  python3 make_words.py frequency_dictionary_en_82_765.txt offensive_en.txt dist.female.first dist.male.first > words_en.txt

One word a line, sorted. A word with a count can be suggested; one without is only known (typed words that are in the
list are never changed). Without a count: rare words, and the offensive ones (LDNOOBW's list), which autocorrect must
never put in your mouth, and first names (US Census 1990, public domain)."""
import sys

RARE = 1_000_000
CONTRACTION = 60_000_000  # SymSpell gives them all a stand-in count of 300000
CHAT = 1_000_000_000      # said far more often than the list's books and web pages would have it
CHAT_WORDS = {'hello', 'hey', 'hi', 'yeah', 'okay', 'ok', 'thanks', 'sorry', 'bye', 'cool', 'nice', 'gonna'}
NAMES = 0.005             # first names at least this common (percent)
MISSING_APOSTROPHE = {'cant', 'wont', 'hes', 'shes'}  # listed, but nearly always a contraction typed without its '

words = {}
for line in open(sys.argv[1], encoding='utf-8-sig'):
    w, n = line.split()
    words[w.lower()] = CONTRACTION if "'" in w else int(n)
rude = {l.strip().lower() for l in open(sys.argv[2], encoding='utf-8')}
for w in CHAT_WORDS: words[w] = max(words.get(w, 0), CHAT)
for f in sys.argv[3:]:
    for line in open(f, encoding='ascii'):
        n, share = line.split()[:2]
        if float(share) >= NAMES: words.setdefault(n.lower(), 0)
for w in MISSING_APOSTROPHE: words.pop(w, None)
for w in sorted(words):
    if not all('a' <= c <= 'z' or c == "'" for c in w): continue
    print(w if words[w] < RARE or w in rude else f'{w} {words[w]}')
