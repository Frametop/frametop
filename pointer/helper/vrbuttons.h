// Frame controller buttons for the relay's button mappings (SteamVR input, see ft-pointer.cpp).
//
// The Frame controllers aren't input devices on the host (no evdev node, no hidraw): only
// SteamVR sees them. So the helper, an overlay client anyway, reads them with SteamVR input
// and sends each press and release to the relay ("vrbtn <hand>/<button> 1|0" on
// @frametop_relay), which does the mapped action, like for a mouse button.
//
// actions/ft_pointer_actions.json has one action set per button, each with one boolean action
// bound to that button's click (actions/bindings_frame_controller.json). Only the sets of
// mapped buttons are active: the relay says which ("vrbind <button>..."; "vrbind *" for all,
// while the settings app captures a button; "vrbind -" for none), and asks again with
// "vrhello" when the helper connects. While a game runs (a scene application), the mapped
// buttons are left to it, unless the list starts with "+games"; capturing takes them anyway. The sets are active at an overlay-global priority, so
// SteamVR delivers the buttons without the helper having input focus, and takes those
// buttons (only those) from the game: a mapped button is Frametop's. That needs SteamVR's
// "Enable global input from overlays (Experimental)" (steamvr/globalActionSetPriority);
// "vrglobal on|off" sets it, "vrstatus" replies with the state as JSON.
//
// Frametop's own hand controllers (pointer/driver/hands) send their buttons here themselves
// ("handbtn", conf/handbuttons.h): while the headset is worn SteamVR delivers these action sets
// nothing from them. Their presses that SteamVR does deliver don't count, told by the action's
// origin (conf/vrdevices.h), so a chord presses once. mappedbuttons.h keeps which buttons are
// mapped and which are down.
#pragma once

#include <openvr.h>

#include "../../conf/vrdevices.h"
#include "mappedbuttons.h"

#include <cstdio>
#include <string>
#include <vector>

class ControllerButtons {
  public:
    // Above SteamVR's own overlay input, inside the overlay-global range.
    static constexpr int32_t kPriority = vr::k_nActionSetOverlayGlobalPriorityMin + 0x100;

    // After VR_Init. The manifest can only be set once per connection.
    void Init(const std::string &manifest) {
        input_ = vr::VRInput();
        const vr::EVRInputError e = input_->SetActionManifestPath(manifest.c_str());
        ok_ = e == vr::VRInputError_None;
        std::printf("controller buttons: action manifest %s: %s\n", manifest.c_str(), ok_ ? "ok" : "error");
        if (!ok_) std::printf("controller buttons: SetActionManifestPath error %d\n", int(e));
        for (int i = 0; i < mappedbuttons::kCount; ++i) {
            std::string name = mappedbuttons::kButtons[i];
            name[name.find('/')] = '_';
            input_->GetActionSetHandle(("/actions/" + name).c_str(), &set_[i]);
            input_->GetActionHandle(("/actions/" + name + "/in/press").c_str(), &action_[i]);
        }
        std::fflush(stdout);
    }

    // "vrbind" arguments (mappedbuttons.h). Returns what's bound now.
    std::string Bind(const char *args) { return mapped_.Bind(args); }

    // "handbtn" arguments at now (s): a hand controller's button (mappedbuttons.h).
    bool Hand(const char *args, double now) { return mapped_.Hand(args, now); }
    bool HandHolds(bool right) const { return mapped_.HandHolds(right); }

    // Every frame, at now (s). send(button, pressed) for each change (mappedbuttons.h). inGame: a
    // scene application is running.
    template <class Send> void Poll(Send send, bool inGame, double now) {
        using mappedbuttons::kCount;
        using Steam = mappedbuttons::Steam;
        inGame_ = inGame;
        std::vector<vr::VRActiveActionSet_t> sets;
        for (int i = 0; i < kCount; ++i)
            if (ok_ && mapped_.Reads(i, inGame)) {
                vr::VRActiveActionSet_t s{};
                s.ulActionSet = set_[i];
                s.nPriority = kPriority;
                sets.push_back(s);
            }
        const bool updated =
            !sets.empty() && input_->UpdateActionState(sets.data(), sizeof sets[0], uint32_t(sets.size())) ==
                                 vr::VRInputError_None;
        for (int i = 0; i < kCount; ++i) {
            const Steam was = steam_[i];
            steam_[i] = Steam::Up;
            active_[i] = false;
            if (mapped_.Reads(i, inGame) && updated) {
                vr::InputDigitalActionData_t d{};
                if (input_->GetDigitalActionData(action_[i], &d, sizeof d, vr::k_ulInvalidInputValueHandle) ==
                    vr::VRInputError_None) {
                    active_[i] = d.bActive;
                    // whose press it is, looked up as it begins
                    if (d.bActive && d.bState) steam_[i] = was != Steam::Up ? was : Origin(d.activeOrigin);
                }
            }
        }
        mapped_.Update(steam_, inGame, now, send);
    }

    // Whether Poll reads any button from SteamVR now (the main loop can't sleep long while it
    // does; a hand controller's wakes it with its datagram).
    bool Watching(bool inGame) const {
        for (int i = 0; ok_ && i < mappedbuttons::kCount; ++i)
            if (mapped_.Reads(i, inGame)) return true;
        return false;
    }

    // The hands' buttons the driver keeps from SteamVR now (mappedbuttons.h).
    std::string Taken(bool inGame) const { return mapped_.Taken(inGame); }

    // {"manifest":true,"global":false,"bound":[...],"active":[...],"hands":[...]}: active = bound
    // and delivered (a controller that has the button is on, and SteamVR lets us have it); hands =
    // held down by a hand controller ("handbtn").
    std::string Status() const {
        using mappedbuttons::kButtons;
        const bool global = vr::VRSettings()->GetBool("steamvr", "globalActionSetPriority", nullptr);
        std::string bound, active, hands;
        for (int i = 0; i < mappedbuttons::kCount; ++i) {
            if (mapped_.IsBound(i)) bound += std::string(bound.empty() ? "" : ",") + "\"" + kButtons[i] + "\"";
            if (active_[i]) active += std::string(active.empty() ? "" : ",") + "\"" + kButtons[i] + "\"";
            if (mapped_.HandDown(i)) hands += std::string(hands.empty() ? "" : ",") + "\"" + kButtons[i] + "\"";
        }
        return std::string("{\"t\":\"vrstatus\",\"manifest\":") + (ok_ ? "true" : "false") +
               ",\"global\":" + (global ? "true" : "false") + ",\"in_game\":" + (inGame_ ? "true" : "false") +
               ",\"games\":" + (mapped_.Games() ? "true" : "false") + ",\"bound\":[" + bound + "],\"active\":[" +
               active + "],\"hands\":[" + hands + "]}";
    }

    static void SetGlobal(bool on) {
        vr::VRSettings()->SetBool("steamvr", "globalActionSetPriority", on);
        std::printf("controller buttons: SteamVR global input from overlays %s\n", on ? "on" : "off");
        std::fflush(stdout);
    }

  private:
    // A press SteamVR delivers: a real controller's, or one of Frametop's hand controllers', by the
    // device it came from. One it can't place counts.
    mappedbuttons::Steam Origin(vr::VRInputValueHandle_t origin) const {
        vr::InputOriginInfo_t o{};
        char model[64] = "";
        if (input_->GetOriginTrackedDeviceInfo(origin, &o, sizeof o) == vr::VRInputError_None &&
            o.trackedDeviceIndex < vr::k_unMaxTrackedDeviceCount)
            vr::VRSystem()->GetStringTrackedDeviceProperty(o.trackedDeviceIndex, vr::Prop_ModelNumber_String, model,
                                                           sizeof model);
        return ftdev::IsFrametopHand(model) ? mappedbuttons::Steam::HandDown : mappedbuttons::Steam::Down;
    }

    vr::IVRInput *input_ = nullptr;
    bool ok_ = false;
    vr::VRActionSetHandle_t set_[mappedbuttons::kCount] = {};
    vr::VRActionHandle_t action_[mappedbuttons::kCount] = {};
    mappedbuttons::Steam steam_[mappedbuttons::kCount] = {};   // what SteamVR said of each, last frame
    bool active_[mappedbuttons::kCount] = {};
    bool inGame_ = false;
    mappedbuttons::Buttons mapped_;
};
