// What vr.cpp and its commands use of vrmouselock.cpp: the 3D mouse locked to one panel (mouse_lock).
#pragma once

namespace ftvr {

void MouseLockCommand(const char *args, char *reply, int size);   // "mouselock [toggle]", and ft-floatd's "mouselock cursor ..."
void UpdateMouseLock();         // each tick: its end, and what the pointer helper, the relay and ft-floatd are told
bool MouseLocked(int panel);    // the mouse is locked to it (its bar and its resize handle stay away: UpdateControls)
void MouseLockEnd(const char *why);

}  // namespace ftvr
