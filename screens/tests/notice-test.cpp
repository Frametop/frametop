// The view notice's words (noticeart.h): what "notice ..." on @ft_screens takes, and what it cuts.
#include "../noticeart.h"

#include <cassert>
#include <cstdio>

using noticeart::Fit;
using noticeart::Notice;
using noticeart::Parse;

int main() {
    Notice n;
    assert(Parse("8 Cameras out of step|Repairing in 5 s", &n));
    assert(!n.off && n.seconds == 8 && n.title == "Cameras out of step" && n.detail == "Repairing in 5 s");
    assert(Parse(" 2.5  Cameras back in step \n", &n) && n.seconds == 2.5 && n.title == "Cameras back in step" && n.detail.empty());
    assert(Parse("4 Title | detail \n", &n) && n.title == "Title" && n.detail == "detail");
    assert(Parse("off", &n) && n.off);
    assert(Parse(" off ", &n) && n.off);
    // seconds are kept in range: a notice can't sit in view for an hour, or flash by unseen
    assert(Parse("3600 Long", &n) && n.seconds == noticeart::kMaxSeconds);
    assert(Parse("0.01 Short", &n) && n.seconds == noticeart::kMinSeconds);
    // not a notice: no seconds, none over 0, no title
    for (const char *bad : {"", "hello", "5", "5 ", "5 |detail only", "0 Title", "-3 Title", "nan Title", "inf Title", "5Title"})
        assert(!Parse(bad, &n));
    assert(!Parse(nullptr, &n));
    // long text is cut, never inside a character
    const std::string longTitle(200, 'a');
    assert(Parse(("5 " + longTitle + "|" + std::string(300, 'b')).c_str(), &n));
    assert(n.title.size() == noticeart::kMaxTitle && n.detail.size() == noticeart::kMaxDetail);
    assert(Fit("caf\xC3\xA9", 4) == "caf" && Fit("caf\xC3\xA9", 5) == "caf\xC3\xA9" && Fit("   ", 10).empty());
    assert(Parse("5 A|B|C", &n) && n.title == "A" && n.detail == "B|C");
    std::puts("notice-test: ok");
    return 0;
}
