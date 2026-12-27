#include "autocorrect.h"

#include "layout.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>

namespace desk {

namespace {
constexpr int64_t kRepeatNs = 250'000'000;  // a key down longer than this may have repeated: how often isn't known
constexpr int64_t kUndoHoldNs = 500'000'000;
constexpr size_t kMaxLen = 24;

// Names and chat words the list doesn't have.
const char* const kAlone[] = {"lol", "lmao", "omg", "btw", "idk", "imo", "tbh", "brb", "afk", "ngl", "irl", "pls", "plz", "thx",
                              "ty", "np", "gg", "wp", "ppl", "bc", "rn", "hmm", "hmmm", "umm", "uhh", "ugh", "haha", "hahaha", "hehe",
                              "yall", "gotta", "wanna", "gimme", "lemme", "kinda", "sorta", "dunno", "nah", "yep", "yup", "nope",
                              "aww", "ooh", "vr", "ar", "xr", "pc", "gpu", "cpu", "ui", "ai", "tv", "usb", "fps", "wifi", "app",
                              "apps", "steamvr", "steamos", "frametop", "github", "youtube", "reddit", "twitch", "tiktok", "whatsapp",
                              "roblox", "minecraft", "fortnite", "vrchat", "playstation", "xbox", "nintendo", "linux", "google",
                              "firefox", "emoji", "emojis", "meme", "memes", "selfie", "vlog", "podcast", "facetime", "livestream",
                              "dropbox", "facebook", "instagram", "spotify", "netflix", "paypal", "airbnb", "chatgpt", "iphone",
                              "ipad", "android", "nano", "sudo", "config", "repo", "readme", "json", "html", "http",
                              "https", "www", "url", "png", "pdf", "admin", "dev", "beta", "demo", "cmd", "exe"};
// The short words a missed space usually sits next to ("inthe", "howare").
const char* const kLinks[] = {"the", "of", "and", "to", "a", "in", "i", "is", "it", "you", "that", "he", "was", "for", "on", "are",
                              "as", "with", "his", "they", "be", "at", "this", "have", "from", "or", "had", "by", "but", "what",
                              "we", "when", "your", "can", "an", "she", "do", "how", "if", "will", "about", "then", "so", "me",
                              "my", "no", "not", "just", "like", "am", "did", "has", "her", "him", "would", "why"};

int slot(char c) { return c == '\'' ? 26 : c - 'a'; }
bool plain(char c) { return (c >= 'a' && c <= 'z') || c == '\''; }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

// How unlikely it is to press one key for another (nats), by how far apart they are.
struct Slips {
    float cost[27][27];
    Slips() {
        float x[27] = {}, y[27] = {};
        for (const KeyPlace& k : kKeys) {
            const int i = k.vk >= 'A' && k.vk <= 'Z' ? k.vk - 'A' : k.vk == kQuote ? 26 : -1;
            if (i >= 0) x[i] = k.at.x, y[i] = k.at.y;
        }
        for (int a = 0; a < 27; ++a)
            for (int b = 0; b < 27; ++b) {
                const float d = std::hypot(x[a] - x[b], y[a] - y[b]) / 19;
                cost[a][b] = a == b ? 0 : d < 1.3f ? 2.6f : d < 2.3f ? 4.6f : 7.0f;
            }
    }
};
const Slips& slips() {
    static const Slips s;
    return s;
}

constexpr float kMissed = 3.6f, kMissedDouble = 1.7f, kMissedQuote = 0.8f, kExtra = 4.4f, kExtraDouble = 2.0f, kSwapped = 2.8f,
                kFirst = 0.9f, kMissedSpace = 4.0f, kCommon = 0.8f;

// How far a word may be from what was typed: short words turn into each other too easily.
float reach(size_t len) { return len <= 2 ? 1.0f : len == 3 ? 3.7f : len <= 5 ? 4.7f : 7.4f; }
}  // namespace

bool AutoCorrect::load(const std::string& path, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = path + " not found";
        return false;
    }
    text_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    words_.clear();
    suggest_.clear();
    double total = 0;
    std::vector<double> counts;
    for (size_t at = 0; at < text_.size();) {
        size_t end = text_.find('\n', at);
        if (end == std::string::npos) end = text_.size();
        size_t n = at;
        while (n < end && plain(text_[n])) ++n;
        if (n > at && n - at <= kMaxLen) {
            const double c = n < end && text_[n] == ' ' ? std::strtod(text_.c_str() + n, nullptr) : 0;
            Word w{static_cast<uint32_t>(at), static_cast<uint8_t>(n - at), 0, -1};
            if (!words_.empty() && text_.compare(at, n - at, text_, words_.back().at, words_.back().len) <= 0) {
                error = path + " isn't sorted at " + text_.substr(at, n - at);
                words_.clear();
                return false;
            }
            words_.push_back(w);
            counts.push_back(c);
            total += c;
        }
        at = end + 1;
    }
    for (size_t i = 0; i < words_.size(); ++i) {
        if (counts[i] <= 0) continue;
        Word& w = words_[i];
        w.rarity = static_cast<float>(-std::log(counts[i] / total));
        if (!suggest_.empty()) {
            const Word& p = suggest_.back();
            while (w.shared < std::min(w.len, p.len) && text_[w.at + w.shared] == text_[p.at + w.shared]) ++w.shared;
        }
        suggest_.push_back(w);
    }
    for (const char* a : kAlone) alone_.insert(a);
    slips();
    if (words_.empty()) error = path + " has no words";
    return !words_.empty();
}

void AutoCorrect::leave_alone(const std::string& words) {
    std::string w;
    for (char c : words + ",") {
        c = lower(c);
        if (plain(c)) w += c;
        else if (!w.empty()) alone_.insert(w), w.clear();
    }
}

float AutoCorrect::rarity(const std::string& w) const {
    const auto it = std::lower_bound(words_.begin(), words_.end(), w,
                                     [&](const Word& a, const std::string& b) { return text_.compare(a.at, a.len, b) < 0; });
    return it != words_.end() && text_.compare(it->at, it->len, w) == 0 ? it->rarity : -2;
}

bool AutoCorrect::knows(const std::string& w) const { return alone_.count(w) != 0 || rarity(w) > -1.5f; }

std::string AutoCorrect::best(const std::string& typed, const std::vector<Near>& odds) const {
    const std::vector<Guess> g = guesses(typed, odds);
    return clear(g) ? g[0].word : "";
}

bool AutoCorrect::clear(const std::vector<Guess>& g) { return g.size() == 1 || (g.size() > 1 && g[1].score - g[0].score >= 1.2f); }

std::vector<AutoCorrect::Guess> AutoCorrect::guesses(const std::string& typed, const std::vector<Near>& odds) const {
    const size_t n = typed.size();
    if (n == 0 || n > kMaxLen || !loaded() || !std::all_of(typed.begin(), typed.end(), plain) || knows(typed)) return {};
    // A plural or possessive the list lacks.
    if (n > 3 && typed[n - 1] == 's' && knows(typed.substr(0, n - (typed[n - 2] == '\'' ? 2 : 1)))) return {};
    // Letters stretched on purpose (sooo, nooo, hmmmm) aren't typos.
    for (size_t i = 2; i < n; ++i)
        if (typed[i] == typed[i - 1] && typed[i] == typed[i - 2]) return {};
    const float limit = reach(n);
    // What each letter costs as each other one: the smaller of the slip and what the model says.
    std::vector<std::array<float, 27>> as(n);
    std::vector<float> extra(n);
    for (size_t i = 0; i < n; ++i) {
        const int t = slot(typed[i]);
        for (int c = 0; c < 27; ++c) {
            float s = slips().cost[t][c];
            if (c != t && i < odds.size()) {
                if (odds[i][c] > 0.01f) s = std::min(s, 0.8f - 0.7f * std::log(odds[i][c]));
                else if (odds[i][t] > 0.9f) s += 0.7f;  // the model was sure (but a finger can still land wrong)
            }
            as[i][c] = c == t ? 0 : s + (i == 0 ? kFirst : 0);
        }
        extra[i] = i > 0 && typed[i] == typed[i - 1] ? kExtraDouble : kExtra;
        if (i < odds.size() && odds[i][t] > 0 && odds[i][t] < 0.5f) extra[i] = std::min(extra[i], 3.2f);
        if (i == 0) extra[i] += kFirst;
    }
    // Edit distance down the sorted list: a word starts from the row of the letters it shares with the one before.
    // row[d][i]: the word's first d letters against the first i typed.
    std::vector<std::vector<float>> row(kMaxLen + 1, std::vector<float>(n + 1, 0.0f));
    for (size_t i = 0; i < n; ++i) row[0][i + 1] = row[0][i] + extra[i];
    std::vector<Guess> best;
    auto offer = [&](float score, const std::string& w) {
        constexpr size_t kMost = 4;
        if (best.size() == kMost && score >= best.back().score) return;
        if (best.size() == kMost) best.pop_back();
        best.insert(std::upper_bound(best.begin(), best.end(), score, [](float a, const Guess& b) { return a < b.score; }), {score, w});
    };
    size_t dead = kMaxLen + 1;  // words sharing this many letters with the last one can't be near enough
    for (const Word& w : suggest_) {
        if (w.shared >= dead) continue;
        dead = kMaxLen + 1;
        const char* s = text_.data() + w.at;
        size_t d = w.shared + 1;
        for (; d <= w.len; ++d) {
            const int c = slot(s[d - 1]);
            const bool twice = d > 1 && s[d - 1] == s[d - 2];
            const float missed = c == 26 ? kMissedQuote : twice ? kMissedDouble : kMissed + (d == 1 ? kFirst : 0);
            std::vector<float>& r = row[d];
            const std::vector<float>& up = row[d - 1];
            r[0] = up[0] + missed;
            float low = r[0];
            for (size_t i = 1; i <= n; ++i) {
                float v = std::min({up[i - 1] + as[i - 1][c], up[i] + missed, r[i - 1] + extra[i - 1]});
                if (d > 1 && i > 1 && s[d - 1] == typed[i - 2] && s[d - 2] == typed[i - 1] && typed[i - 1] != typed[i - 2])
                    v = std::min(v, row[d - 2][i - 2] + kSwapped);
                r[i] = v;
                low = std::min(low, v);
            }
            // A swap reaches two rows back, so both must be out.
            if (low > limit && *std::min_element(up.begin(), up.end()) + kSwapped > limit) {
                dead = d;
                break;
            }
        }
        if (d <= w.len) continue;
        const float cost = row[w.len][n];
        if (cost <= limit) offer(cost + kCommon * w.rarity, std::string(s, w.len));
    }
    // Two words run together, one of them a very common short one.
    static const std::set<std::string> links(std::begin(kLinks), std::end(kLinks));
    if (n >= 4)
        for (size_t i = 1; i < n; ++i) {
            const std::string a = typed.substr(0, i), b = typed.substr(i);
            if ((!links.count(a) && !links.count(b)) || (a.size() == 1 && a != "a" && a != "i") || b.size() == 1) continue;
            const float ra = rarity(a), rb = rarity(b);
            // The second word mostly follows from the first, so it counts for half.
            if (ra >= 0 && rb >= 0 && std::max(ra, rb) < 9.5f)
                offer(kMissedSpace + kCommon * (std::max(ra, rb) + 0.5f * std::min(ra, rb)), a + " " + b);
        }
    return best;
}

void AutoCorrect::moved() {
    // In the middle of a word: the rest of it may come. Else the next word may land anywhere, also inside another.
    if (!word_.empty()) unsure_ = true;
    clicked_ = starts_ = true;
    undo_.on = false;
}

void AutoCorrect::let_go(std::vector<Key>& out) {
    for (auto it = down_.begin(); it != down_.end();) {
        out.push_back(Key{Key::Up, it->first});
        it = down_.erase(it);
    }
}

// Turns `from`, which stands before the cursor with its tail and `after` spaces, into `to`.
void AutoCorrect::replace(const std::string& from, const std::string& to, const std::vector<Typed>& tail, size_t after,
                          std::vector<Key>& out) {
    let_go(out);  // a letter still down wouldn't type again
    const bool shifted = shift_;
    bool down = shift_;
    auto shift = [&](bool on) {
        if (on != down) out.push_back(Key{on ? Key::Down : Key::Up, kShift});
        down = on;
    };
    auto tap = [&](int vk, bool with_shift) {
        shift(with_shift);
        out.push_back(Key{Key::Tap, vk, with_shift});
    };
    size_t same = 0;
    while (same < from.size() && same < to.size() && from[same] == to[same]) ++same;
    for (size_t i = same; i < from.size() + tail.size() + after; ++i) tap(kBackspace, false);
    for (size_t i = same; i < to.size(); ++i) {
        const char c = to[i];
        if (c == '\'') tap(kQuote, false);
        else if (c == ' ') tap(kSpace, false);
        else tap(lower(c) - 'a' + 'A', c != lower(c));
    }
    for (const Typed& t : tail) tap(t.vk, t.shift);
    for (size_t i = 0; i < after; ++i) tap(kSpace, false);
    shift(shifted);
}

bool AutoCorrect::fix(std::vector<Key>& out) {
    if (unsure_ || caps || !loaded()) return false;
    // Opening quotes and brackets, the word, closing punctuation.
    size_t b = 0, e = word_.size();
    auto is = [&](size_t i, std::initializer_list<std::pair<int, bool>> any) {
        for (const auto& k : any)
            if (word_[i].vk == k.first && word_[i].shift == k.second) return true;
        return false;
    };
    while (b < e && is(b, {{kQuote, true}, {kQuote, false}, {'9', true}, {219, false}})) ++b;
    while (e > b && is(e - 1, {{188, false}, {190, false}, {186, false}, {186, true}, {'1', true}, {191, true}, {'0', true},
                               {221, false}, {kQuote, true}, {kQuote, false}}))
        --e;
    std::string typed, low;
    std::vector<Near> odds;
    for (size_t i = b; i < e; ++i) {
        const Typed& t = word_[i];
        if (t.vk == kQuote && !t.shift) {
            typed += '\'';
        } else if (t.vk >= 'A' && t.vk <= 'Z') {
            if (t.shift && i > b) return false;  // LOL, iPhone: meant
            typed += static_cast<char>(t.shift ? t.vk : t.vk - 'A' + 'a');
        } else {
            return false;
        }
        low += lower(typed.back());
        odds.push_back(t.odds);
    }
    if (low.empty() || alone_.count(low) || (clicked_ && low.size() < 4)) return false;
    if (typed[0] != low[0] && !starts_) return false;  // a capital inside a sentence: a name
    std::vector<Guess> found = guesses(low, odds);
    if (low == "i") found = {{0, "I"}};
    for (Guess& g : found) {  // capitals
        std::string& w = g.word;
        if (w.compare(0, 2, "i'") == 0 || w.compare(0, 2, "i ") == 0) w[0] = 'I';
        if (size_t at = w.find(" i"); at != std::string::npos && at + 2 == w.size()) w[at + 1] = 'I';
        if (typed[0] != low[0] && w[0] >= 'a' && w[0] <= 'z') w[0] = static_cast<char>(w[0] - 'a' + 'A');
    }
    if (found.empty() || found[0].word == typed) return false;
    const bool sure = clear(found);
    undo_.tail.assign(word_.begin() + static_cast<long>(e), word_.end());
    undo_.on = sure;
    undo_.typed = typed;
    undo_.put = sure ? found[0].word : typed;
    if (!sure) return false;
    replace(typed, undo_.put, undo_.tail, 0, out);
    ++fixes;
    return true;
}

void AutoCorrect::keep() {
    std::string low;
    for (char c : undo_.typed) low += lower(c);
    alone_.insert(low);
    ++undone;
}

void AutoCorrect::put_back(std::vector<Key>& out, bool for_good) {
    replace(undo_.put, undo_.typed, undo_.tail, 1, out);
    undo_.on = false;
    if (for_good) keep();
}

std::vector<Key> AutoCorrect::feed(int64_t ts, const std::vector<Key>& keys) {
    std::vector<Key> out;
    for (const Key& k : keys) {
        if (k.vk == kShift) {
            if (k.kind != Key::Tap) shift_ = k.kind == Key::Down;
            out.push_back(k);
            continue;
        }
        if (k.vk == kCtrl) {  // highlighting words: the arrows that come with it count below
            out.push_back(k);
            continue;
        }
        if (k.vk == kCaps) {
            unsure_ = unsure_ || !word_.empty();
            out.push_back(k);
            continue;
        }
        if (k.kind == Key::Up) {
            if (k.vk == kBackspace && undo_held_) {  // it only put a word back
                undo_held_ = 0;
                continue;
            }
            const auto it = down_.find(k.vk);
            if (it == down_.end()) continue;  // let go already, for a correction
            if (ts - it->second > kRepeatNs) {
                undo_.on = false;
                if (k.vk != kSpace && k.vk != kEnter && k.vk != kTab) unsure_ = true;
            }
            down_.erase(it);
            out.push_back(k);
            continue;
        }
        if (k.vk == kBackspace && undo_.on && k.untype) {  // Space began a swipe: no word ended, so no fix either
            put_back(out, false);
            out.push_back(k);
            unsure_ = true;
            continue;
        }
        if (k.vk == kBackspace && undo_.on) {
            put_back(out, true);
            if (k.kind == Key::Down) undo_held_ = ts;
            continue;
        }
        undo_.on = false;
        for (const auto& d : down_)  // a letter that has been repeating meanwhile
            if (ts - d.second > kRepeatNs && d.first != kSpace && d.first != kEnter) unsure_ = true;
        if (k.vk == kSpace) fix(out);
        out.push_back(k);
        if (k.kind == Key::Down) down_[k.vk] = ts;
        if (k.vk == kSpace || k.vk == kEnter || k.vk == kTab) {
            if (k.vk != kSpace) starts_ = true;
            else if (!word_.empty()) starts_ = word_.back().vk == 190 || ((word_.back().vk == '1' || word_.back().vk == 191) && word_.back().shift);
            word_.clear();
            unsure_ = clicked_ = false;
        } else if (k.vk == kBackspace) {
            if (word_.empty()) unsure_ = true;  // back into the word before
            else word_.pop_back();
        } else if (k.vk == kEsc || (k.vk >= 37 && k.vk <= 40)) {
            word_.clear();
            unsure_ = true;
        } else if (word_.size() < 64) {
            word_.push_back({k.vk, k.shift, k.odds});
        } else {
            unsure_ = true;
        }
    }
    if (undo_held_ && ts - undo_held_ > kUndoHoldNs) {
        undo_held_ = 0;
        out.push_back(Key{Key::Down, kBackspace});
        down_[kBackspace] = ts;
        unsure_ = true;
    }
    return out;
}

}  // namespace desk
