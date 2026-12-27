// The keys' click: made here, handed once to the sound server (PulseAudio's sample cache, which PipeWire has too), and
// played by name. Between keys nothing runs.
#pragma once

#include <cstdint>
#include <vector>

struct pa_threaded_mainloop;
struct pa_context;

namespace desk {

std::vector<int16_t> make_click(bool big, float volume);   // 48 kHz mono; BIG: Space, Enter, Backspace

class Clicks {
public:
    ~Clicks() { stop(); }
    void start(float volume);   // 0..1; 0: silent
    void stop();
    void play(bool big);        // never waits; silent until the sound server has the clicks

private:
    void upload(bool big);
    static void changed(pa_context *c, void *self);
    pa_threaded_mainloop *loop_ = nullptr;
    pa_context *context_ = nullptr;
    float volume_ = 0;
    std::vector<int16_t> click_[2];
};

}  // namespace desk
