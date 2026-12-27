# English word list for the surface keyboard's autocorrect

`words_en.txt`: one word a line; the ones with a count (how common they are) can be suggested, the others are only known.
Made by `make_words.py` from:

- [SymSpell](https://github.com/wolfgarbe/SymSpell)'s `frequency_dictionary_en_82_765.txt` (as shipped in symspellpy
  6.10.2), MIT: `LICENSE`. SymSpell made it from [Google Books Ngram](http://storage.googleapis.com/books/ngrams/books/datasetsv2.html)
  counts ([CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)) and [SCOWL](http://wordlist.aspell.net/)'s words
  (`SCOWL-Copyright`).
- First names from the US Census of 1990 (public domain, as shipped in the Python package `names` 0.3.0): only known.
- [LDNOOBW](https://github.com/LDNOOBW/List-of-Dirty-Naughty-Obscene-and-Otherwise-Bad-Words)'s English list
  ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)): the words on it are never suggested.

Changes: rare and offensive words lost their counts, contractions and a few chat words got new ones, `cant`, `wont`, `hes`
and `shes` are out.
