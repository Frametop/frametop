// Autocorrect for the desk keyboard (DESK_AUTOCORRECT, off by default). It is UmeFrame's (MIT,
// github.com/Minty245/UmeFrame, auto_correct.cpp), without its row of other words. Meta's model types letter by
// letter and knows no words. When you type a space, the word before it is looked at: a word the list knows is left
// alone; another one is replaced by the likeliest listed word, if there is a clear one. Backspace right after puts back
// what you typed, and that word is then left alone.
//
// How likely a listed word is: how common it is, and how easily it turns into what was typed: neighboring keys, a letter
// missed, typed twice or swapped with the next, and what the model itself held possible at each press.
//
// It can't see the text on screen, only the keys it sent, so it keeps to words it saw from their first letter to the
// space: after the arrows, a click, hands away from the keyboard, or a key held long enough to repeat, the word at hand
// is left alone. So are names (a capital inside a sentence). Only plain words: anything with digits, @, /, _ or a dot inside (addresses, paths, most passwords) stays.
// Nothing typed is written anywhere.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "keys.h"

namespace desk {

class AutoCorrect {
public:
    using Near = std::array<float, 27>;  // the model's probability of A-Z and ' at a press

    // The word list (desk/words/words_en.txt): "word count", or just "word" for one never suggested. Sorted.
    bool load(const std::string& path, std::string& error);
    bool loaded() const { return !words_.empty(); }
    void leave_alone(const std::string& words);  // more words to leave alone: names, slang (spaces or commas between)

    // The keys typed now, in; the keys to send, out. Call it every frame (also without keys).
    std::vector<Key> feed(int64_t ts, const std::vector<Key>& keys);
    void moved();  // the text cursor may be elsewhere: a click, hands away from the keyboard for a while

    // The word it would put for this one (lower case), or "" to leave it. odds: per letter, may be empty.
    std::string best(const std::string& typed, const std::vector<Near>& odds) const;

    bool caps = false;  // Caps Lock is on: what's typed is meant that way

    int fixes = 0, undone = 0;  // for the log

private:
    struct Word {
        uint32_t at;     // in text_
        uint8_t len;
        uint8_t shared;  // letters it shares with the start of the suggestable word before it
        float rarity;    // -ln(how common); < 0: never suggested
    };
    struct Typed {
        int vk;
        bool shift;
        Near odds;
    };
    struct Undo {
        bool on = false;
        std::string typed, put;  // as they stood on screen
        std::vector<Typed> tail;
    };
    bool knows(const std::string& w) const;
    float rarity(const std::string& w) const;  // < 0: not suggestable
    struct Guess {
        float score;  // less is likelier
        std::string word;
    };
    std::vector<Guess> guesses(const std::string& typed, const std::vector<Near>& odds) const;  // the best first
    bool fix(std::vector<Key>& out);
    static bool clear(const std::vector<Guess>& g);  // the first is likelier than the others by enough
    void keep();  // the word as typed is meant: left alone from now on
    void put_back(std::vector<Key>& out, bool for_good);
    void replace(const std::string& from, const std::string& to, const std::vector<Typed>& tail, size_t after,
                 std::vector<Key>& out);
    void let_go(std::vector<Key>& out);

    std::string text_;
    std::vector<Word> words_, suggest_;
    std::set<std::string> alone_;
    std::vector<Typed> word_;     // typed since the last space
    bool unsure_ = false;         // ...but not from the word's start, or not all of it
    bool clicked_ = false;        // the first word after a click: maybe in the middle of another one
    bool starts_ = true;          // the word starts a sentence
    bool shift_ = false;
    std::map<int, int64_t> down_;  // keys held down, since when
    Undo undo_;
    int64_t undo_held_ = 0;  // Backspace put a word back and is still down, since when: it deletes if it stays down
};

}  // namespace desk
