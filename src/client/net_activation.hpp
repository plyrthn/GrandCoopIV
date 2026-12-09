#pragma once

// Turns the engine's own network layer on inside a single player session.
// The game ships a full MP stack (netId based entity sync, vehicle/wheel networking)
// that stays dormant in SP: IS_NETWORK_GAME_RUNNING=0, no session, SP entities get netId 0.
// This forces a LAN session up so those components initialise, to see whether the engine
// will then drive things like wheel/vehicle sync for us instead of the hand-rolled UDP sync.
//
// Hashes verified against reference/natives/NativesNew.dat:
//   485979092  = IS_NETWORK_GAME_RUNNING      (0x1CF773D4)
//   1876575139 = NETWORK_SET_LAN_SESSION      (0x6FDA43A3, bool arg)
//   1542063586 = NETWORK_HOST_GAME            (0x5BEA05E2, arg meaning unconfirmed, see below)
//   480738964  = NETWORK_HOST_GAME_SUCCEEDED  (0x1CA77E94)
//   1706572539 = NETWORK_IS_SESSION_STARTED   (0x65B83AFB)
//   698834207  = NETWORK_GET_GAME_MODE        (0x29A75D1F)

#include "iv_natives.hpp"

namespace gciv {

class NetActivation {
public:
    // Call every tick. Returns true once the activation sequence has run (or was skipped).
    bool Tick(bool enabled) {
        if (done_) return true;
        if (!enabled) {
            done_ = true;
            return true;
        }

        // wait until the world is actually usable before poking the engine net stack
        iv::Ped ped = iv::GetLocalPlayerPed();
        if (!iv::DoesCharExist(ped)) return false;
        if (IVHooks::Instance().IsLoadscreenShown()) return false;

        LogState("baseline");

        // LAN session flag. LAN mode keeps it off the internet; the mod's own co-op runs
        // over separate UDP, so this only initialises the engine-side components.
        iv::Call<void>(0x6FDA43A3u, true);
        LogState("after NETWORK_SET_LAN_SESSION(true)");

        // host a session. The arg's meaning is unconfirmed: the PC handler (0xBD8630) reads
        // several dwords off the script arg block, and gameMode tracked the value passed (15),
        // so it may be a game type rather than a player count. hostSucceeded came back 0 in SP.
        iv::Call<void>(0x5BEA05E2u, 15);
        bool ok = iv::Call<bool>(0x1CA77E94u);
        GCIV_LOG("NetActivation: NETWORK_HOST_GAME(15) hostSucceeded=%d", ok ? 1 : 0);

        LogState("after NETWORK_HOST_GAME");

        // does the local ped get a network id now? SP entities were netId 0 before this.
        uint32_t netId = 0xFFFFFFFFu;
        iv::GetNetworkIdFromPed(ped, &netId);
        GCIV_LOG("NetActivation: local ped=%d netId=%u (was 0/none in SP)", ped, netId);

        done_ = true;
        return true;
    }

    bool Done() const { return done_; }

private:
    void LogState(const char* stage) {
        GCIV_LOG("NetActivation: %s running=%d session=%d started=%d gameMode=%d",
                 stage,
                 iv::Call<bool>(0x1CF773D4u) ? 1 : 0,
                 iv::Call<bool>(0x6E2B38F3u) ? 1 : 0,
                 iv::Call<bool>(0x65B83AFBu) ? 1 : 0,
                 static_cast<int>(iv::Call<int>(0x29A75D1Fu)));
    }

    bool done_ = false;
};

} // namespace gciv