// Float in World (user, 2026-12-21: "lets the user have that specific window stay showing while they
// are inside of a game", for a YouTube video or a picture of the key bindings beside a chill game): a
// panel with it on stays where it is through a game, though Frametop pauses and hides the rest. The
// setting, its memory and SteamVR's answers are vrgamefloat.cpp's; this is what they decide.
// Header only, no OpenVR, so its test runs anywhere (screens/tests/gamefloat-test.cpp).
#pragma once

#include <cstdint>

namespace gamefloat {

// A pause outlives its game by the relay's RESUME_DELAY (input/game_pause.py, 5 s), and the next scene of
// the same game can start in that time: the panel stays through it rather than blink. No longer: a pause
// that goes on after that is one you made, and it hides everything.
constexpr int64_t kLingerMs = 8000;

// A VR game is on: it runs, or its pause goes on just after it ended. `sinceGameMs`: how long ago the
// last one ended, negative for none yet.
inline bool VrGameOn(bool running, bool paused, int64_t sinceGameMs) {
    return running || (paused && sinceGameMs >= 0 && sinceGameMs < kLingerMs);
}

// The panel shows for this setting, a VR game on or a flat one in SteamVR's theater. The hide key still hides it where the key hides the rest (`keyHides`).
inline bool Floats(bool set, bool inGame, bool keyHides) { return set && inGame && !keyHides; }

// Its lasers, its bar and an aim at it are left to the game: it shows only for this setting, the
// dashboard is closed, and nothing holds it. A controller swung past a video mustn't lose its game.
// With the dashboard open the game has no controllers to lose, and it works as any panel does.
inline bool LeftToGame(bool onlyFloats, bool dashUp, bool held) { return onlyFloats && !dashUp && !held; }

}  // namespace gamefloat
