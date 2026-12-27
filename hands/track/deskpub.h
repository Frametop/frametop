// The desk file (include/fh_desk.h): the hands Meta's model saw this step, for the desk keyboard.
#pragma once

#include "questhands.h"

#include <cstdint>
#include <string>
#include <vector>

#include "../include/fh_desk.h"

class DeskPublisher {
public:
    ~DeskPublisher();
    bool open(const std::string &dir, std::string &err);
    // SEEN: QuestHands::seen_at(this step). At most one hand a side goes out, the surer one.
    void write(const std::vector<QuestHands::Seen> &seen, uint64_t capture_ns);
    // Puts SEEN into OUT (all but its sequence number); write()'s part without the file, for the tests.
    static void fill(const std::vector<QuestHands::Seen> &seen, uint64_t capture_ns, fh_desk_t &out);

private:
    fh_desk_t *out_ = nullptr;
    uint64_t seq_ = 0;
};
