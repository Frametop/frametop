// What vr.cpp and its commands use of vrcarry.cpp: carry_toggle's carry and carry-all.
#pragma once

namespace ftvr {

void UpdateCarryFollow();   // each tick, before the carried panel's own move: carry-all's panels and a pending take
bool CarryLetGo(const char *by);   // a carry_toggle carry ends where it is: true if one did
void CarryFollowEnd();      // carry-all ends (its panels stay where they are)
void CarryToggle(char *reply, int size);   // "carry toggle": start a carry, or carry-all on or off during one
void CarryTakeSoon(int panel);   // "carry take": carry that panel once ft-floatd has placed it
void CarryTakeCancel();     // ...or not (a VR game paused us)
bool CarryAllOn();          // carry-all is on
bool CarryAllHas(int panel);   // ...and moves this panel

}  // namespace ftvr
