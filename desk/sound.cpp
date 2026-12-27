#include "sound.h"

#include <pulse/pulseaudio.h>

#include <algorithm>
#include <cmath>

namespace desk {

namespace {
constexpr const char *kNames[2] = {"frametop-desk-key", "frametop-desk-big"};
}

// UmeFrame's key click (MIT, github.com/Minty245/UmeFrame, tools/key_sound.h): a low thump and a higher tap.
std::vector<int16_t> make_click(bool big, float volume) {
    constexpr float kRate = 48000, kLong = 0.035f;
    const float low = big ? 217 : 310, high = big ? 1120 : 1600;
    std::vector<int16_t> out(static_cast<size_t>(kRate * kLong));
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = static_cast<float>(i) / kRate, w = 6.2831853f * t;
        const float v = std::sin(w * low) * std::exp(-t * 150) * 0.5f + std::sin(w * high) * std::exp(-t * 300) * 0.5f;
        const float edge = std::min({1.0f, t / 0.002f, (kLong - t) / 0.006f});   // no pops at either end
        out[i] = static_cast<int16_t>(std::clamp(v * edge * volume, -1.0f, 1.0f) * 32767);
    }
    return out;
}

void Clicks::upload(bool big) {
    const pa_sample_spec spec{PA_SAMPLE_S16LE, 48000, 1};
    pa_stream *s = pa_stream_new(context_, kNames[big], &spec, nullptr);
    if (!s) return;
    pa_stream_set_state_callback(s, [](pa_stream *st, void *click) {
        const auto &pcm = *static_cast<const std::vector<int16_t> *>(click);
        switch (pa_stream_get_state(st)) {
            case PA_STREAM_READY:
                pa_stream_write(st, pcm.data(), pcm.size() * sizeof pcm[0], nullptr, 0, PA_SEEK_RELATIVE);
                pa_stream_finish_upload(st);
                break;
            case PA_STREAM_TERMINATED:
            case PA_STREAM_FAILED:
                pa_stream_unref(st);
                break;
            default:
                break;
        }
    }, &click_[big]);
    if (pa_stream_connect_upload(s, click_[big].size() * sizeof(int16_t)) < 0) pa_stream_unref(s);
}

void Clicks::changed(pa_context *c, void *self) {
    if (pa_context_get_state(c) != PA_CONTEXT_READY) return;
    static_cast<Clicks *>(self)->upload(false);
    static_cast<Clicks *>(self)->upload(true);
}

void Clicks::start(float volume) {
    if (volume <= 0) return stop();
    if (loop_ && volume == volume_) {   // the sound server went (its restart forgets the clicks): connect again
        pa_threaded_mainloop_lock(loop_);
        const bool good = PA_CONTEXT_IS_GOOD(pa_context_get_state(context_));
        pa_threaded_mainloop_unlock(loop_);
        if (good) return;
    }
    stop();
    volume_ = volume;
    for (const bool big : {false, true}) click_[big] = make_click(big, volume);
    if (!(loop_ = pa_threaded_mainloop_new())) return;
    context_ = pa_context_new(pa_threaded_mainloop_get_api(loop_), "Frametop desk keyboard");
    if (!context_) return stop();
    pa_context_set_state_callback(context_, changed, this);
    if (pa_context_connect(context_, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0 || pa_threaded_mainloop_start(loop_) < 0) stop();
}

void Clicks::stop() {
    if (loop_) pa_threaded_mainloop_stop(loop_);
    if (context_) pa_context_disconnect(context_), pa_context_unref(context_);
    if (loop_) pa_threaded_mainloop_free(loop_);
    context_ = nullptr, loop_ = nullptr;
}

void Clicks::play(bool big) {
    if (!loop_) return;
    pa_threaded_mainloop_lock(loop_);
    if (pa_context_get_state(context_) == PA_CONTEXT_READY)
        if (pa_operation *op = pa_context_play_sample(context_, kNames[big], nullptr, PA_VOLUME_NORM, nullptr, nullptr)) pa_operation_unref(op);
    pa_threaded_mainloop_unlock(loop_);
}

}  // namespace desk
