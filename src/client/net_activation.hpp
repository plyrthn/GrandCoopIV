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

#ifdef GCIV_DEBUG
extern "C" {
inline void* gcWantedTramp = nullptr;
inline void* gcLogWantedFn = nullptr;
inline uintptr_t gcWantedBase = 0;
void GcWantedStub();
}
__asm__(
    ".text\n"
    ".globl _GcWantedStub\n"
    "_GcWantedStub:\n"
    "pushal\n"
    "pushfl\n"
    "pushl 0x1c(%esp)\n"
    "leal 0x28(%esp),%eax\n"
    "pushl %eax\n"
    "call *_gcLogWantedFn\n"
    "addl $8,%esp\n"
    "popfl\n"
    "popal\n"
    "jmp *_gcWantedTramp\n");

// sp[0]=return address, sp[1..4]=stack args. Also dumps stack words that point into the exe.
extern "C" inline void __attribute__((cdecl)) GcLogWanted(const uint32_t* sp, uint32_t self) {
    static int n = 0;
    if (n++ > 200) return;
    char line[256];
    int len = snprintf(line, sizeof(line), "WANTEDCORE this=%08X level=%u a0=%u a2=%u send=%u ret=+%X stack:",
                       self, sp[2], sp[1], sp[3], sp[4], static_cast<unsigned>(sp[0] - gcWantedBase));
    for (int i = 1; i < 24 && len < 230; ++i) {
        const uint32_t v = sp[i];
        if (v > gcWantedBase && v < gcWantedBase + 0x1400000u)
            len += snprintf(line + len, sizeof(line) - len, " +%X", static_cast<unsigned>(v - gcWantedBase));
    }
    GCIV_LOG("%s", line);
}
#endif

namespace gciv {

class NetActivation {
public:
    // Call every tick. Returns true once the activation sequence has run (or was skipped).
    bool Tick(bool enabled) {
        if (done_) {
            PollSession();
            SuppressWanted();
            if (!lateDumped_ && activatedAt_ && GetTickCount() - activatedAt_ > 30000) {
                lateDumped_ = true;
                DumpExeImage("plugins/GrandCoopIV_exe_late.bin");
            }
            ProbeNewEntities();
            return true;
        }
        if (!enabled) {
            done_ = true;
            return true;
        }

        // wait until the world is actually usable before poking the engine net stack
        iv::Ped ped = iv::GetLocalPlayerPed();
        if (!iv::DoesCharExist(ped)) return false;
        if (IVHooks::Instance().IsLoadscreenShown()) return false;

        ResolveSession();
        iv::StoreWantedLevel(iv::GetPlayerId(), &baseWanted_);
        LogState("baseline");
        LogSession("baseline");

        // LAN session flag. LAN mode keeps it off the internet; the mod's own co-op runs
        // over separate UDP, so this only initialises the engine-side components.
        iv::Call<void>(0x6FDA43A3u, true);
        LogState("after NETWORK_SET_LAN_SESSION(true)");

        GCIV_DBG("NNFLOW calling NETWORK_HOST_GAME ped=%d loadscreen=%d", ped, IVHooks::Instance().IsLoadscreenShown() ? 1 : 0);
        // PC handler (0xBD8630) reads six args: (gameMode, ranked, slots, private, episode, maxTeams),
        // same shape as hostGameE1 in the GTA Connected / IV-Network docs. Mode 16 is Free Mode.
        // The host is async: poll NETWORK_HOST_GAME_PENDING / _SUCCEEDED over the next ticks.
        DumpHostCode();
        PatchNullNetObjGetter();
        HookWantedCore();
        DumpExeImage();
        const int episode = static_cast<int>(iv::GetCurrentEpisode());
        iv::Call<void>(0x5BEA05E2u, 16, 0, 2, 0, episode, 0);
        GCIV_DBG("NNFLOW NETWORK_HOST_GAME returned");
        stage_ = Stage::Hosting;
        stageAt_ = GetTickCount();
        GCIV_LOG("NetActivation: NETWORK_HOST_GAME(16,0,2,0,%d,0) issued", episode);

        LogState("after NETWORK_HOST_GAME");
        LogSession("right after host call");

        // does the local ped get a network id now? SP entities were netId 0 before this.
        uint32_t netId = 0xFFFFFFFFu;
        iv::GetNetworkIdFromPed(ped, &netId);
        GCIV_LOG("NetActivation: local ped=%d netId=%u (was 0/none in SP)", ped, netId);

        activatedAt_ = GetTickCount();
        ResolveSession();
        LogSession("after host");
        done_ = true;
        return true;
    }

    // Call every tick. NETWORK_HOST_GAME in SP makes the engine request a session restart
    // (CGameLogic::RestartSession at 0x942B20 stores the new session type and sets the
    // need-restart flag), which reloads into a fresh game. Drop that request while the window
    // is open so the SP world stays; the data is just three globals, no code is patched.
    void GuardRestart(bool enabled) {
        if (!enabled || !done_ || activatedAt_ == 0 || !sessionOk_) return;
        const uint32_t now = GetTickCount();
        if (now - activatedAt_ > 30000) return;
        if (*needRestart_) {
            GCIV_LOG("NetActivation: restart requested (type %u -> %u), cleared at t+%ums",
                     *sessionType_, *newSessionType_, now - activatedAt_);
            *needRestart_ = 0;
            *newSessionType_ = *sessionType_;
            ++cleared_;
        }
    }

    bool Done() const { return done_; }

    // Debug flow trace: call every tick. Logs one NNFLOW line whenever the engine session state,
    // loadscreen, local ped handle or position changes, so a session restart (new ped, big jump,
    // loadscreen) shows up with a timestamp relative to NETWORK_HOST_GAME.
    void Trace(bool enabled) {
#ifdef GCIV_DEBUG
        if (!enabled || !done_ || activatedAt_ == 0) return;
        const uint32_t now = GetTickCount();
        if (now - lastTrace_ < 250) return;
        lastTrace_ = now;

        iv::Ped ped = iv::GetLocalPlayerPed();
        const bool exists = iv::DoesCharExist(ped);
        float x = 0, y = 0, z = 0;
        if (exists) iv::GetCharCoordinates(ped, &x, &y, &z);
        Snap cur;
        cur.running = iv::Call<bool>(0x1CF773D4u);
        cur.session = iv::Call<bool>(0x6E2B38F3u);
        cur.started = iv::Call<bool>(0x65B83AFBu);
        cur.gameMode = static_cast<int>(iv::Call<int>(0x29A75D1Fu));
        cur.loading = IVHooks::Instance().IsLoadscreenShown();
        cur.faded = iv::IsScreenFadedOut();
        cur.ped = ped;
        cur.exists = exists;
        iv::StoreWantedLevel(iv::GetPlayerId(), &cur.wanted);
        if (sessionOk_) { cur.sType = *sessionType_; cur.nType = *newSessionType_; cur.need = *needRestart_; }
        cur.x = x; cur.y = y; cur.z = z;

        const float dx = cur.x - last_.x, dy = cur.y - last_.y;
        const bool jumped = haveLast_ && (dx * dx + dy * dy) > 50.0f * 50.0f;
        const bool changed = !haveLast_ || cur.running != last_.running || cur.session != last_.session ||
                             cur.started != last_.started || cur.gameMode != last_.gameMode ||
                             cur.loading != last_.loading || cur.faded != last_.faded ||
                             cur.ped != last_.ped || cur.exists != last_.exists ||
                             cur.wanted != last_.wanted || cur.sType != last_.sType || cur.nType != last_.nType || cur.need != last_.need;
        if (changed || jumped) {
            GCIV_DBG("NNFLOW t+%ums running=%d session=%d started=%d mode=%d loading=%d faded=%d ped=%d exists=%d pos=(%.1f,%.1f,%.1f) sess=%u new=%u need=%u cleared=%u wanted=%u%s",
                     now - activatedAt_, cur.running, cur.session, cur.started, cur.gameMode, cur.loading, cur.faded,
                     cur.ped, cur.exists, cur.x, cur.y, cur.z, cur.sType, cur.nType, cur.need, cleared_, cur.wanted,
                     jumped ? " JUMP" : (haveLast_ && cur.ped != last_.ped ? " PED-CHANGED" : ""));
        }
        last_ = cur;
        haveLast_ = true;
#else
        (void)enabled;
#endif
    }

private:
    // 1.2.0.59 CGameLogic globals, read from the accessors' own operands so ASLR and relocs are
    // already applied: GetCurrentSessionType 0x942720, GetNewSessionType 0x942730,
    // NeedToRestartSession 0x9428A0 (VAs at the exe's 0x400000 preferred base).
    void ResolveSession() {
        if (sessionResolved_) return;
        sessionResolved_ = true;
        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
        auto at = [&](uintptr_t va) { return reinterpret_cast<const uint8_t*>(base + (va - 0x400000)); };
        const uint8_t* a = at(0x942720);
        const uint8_t* b = at(0x942730);
        const uint8_t* c = at(0x9428A0);
        if (a[0] != 0xA1 || b[0] != 0xA1 || c[0] != 0xA0) {
            GCIV_LOG("NetActivation: session globals not found (exe layout differs), restart guard off");
            return;
        }
        sessionType_    = *reinterpret_cast<volatile uint32_t* const*>(a + 1);
        newSessionType_ = *reinterpret_cast<volatile uint32_t* const*>(b + 1);
        needRestart_    = *reinterpret_cast<volatile uint8_t* const*>(c + 1);
        sessionOk_ = true;
    }

    // One-off debug dump of the unpacked exe image next to the log so the packed functions can be
    // read offline in r2. Offsets are image-relative, unreadable pages are zero filled.
    void DumpExeImage(const char* file = "plugins/GrandCoopIV_exe.bin") {
#ifdef GCIV_DEBUG
        char path[MAX_PATH];
        if (!GetModuleFileNameA(nullptr, path, MAX_PATH)) return;
        char* slash = strrchr(path, '/');
        if (!slash) slash = strrchr(path, 0x5C);
        if (!slash) return;
        strcpy(slash + 1, file);
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) return;
        const uint8_t* base = reinterpret_cast<const uint8_t*>(GetModuleHandleA(nullptr));
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        const size_t size = nt->OptionalHeader.SizeOfImage;
        FILE* f = fopen(path, "wb");
        if (!f) return;
        static uint8_t zeros[4096];
        for (size_t off = 0; off < size; off += 4096) {
            MEMORY_BASIC_INFORMATION mbi;
            const bool ok = VirtualQuery(base + off, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT &&
                            !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD));
            fwrite(ok ? base + off : zeros, 1, 4096, f);
        }
        fclose(f);
        GCIV_LOG("NetActivation: exe image dumped (%zu bytes, base=0x%08X)", size, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(base)));
#endif
    }

    // Hosting a Free Mode session makes the engine hand the player 6 stars about 1.7s after the
    // session starts (seen in the NNFLOW trace). Drop anything above the pre-activation level for
    // the first 15s so the player isn't wanted on join.
    void SuppressWanted() {
        if (activatedAt_ == 0) return;
        const uint32_t age = GetTickCount() - activatedAt_;
        // the stars came back about once a second after every clear, so also cap the max level
        // for a while, then hand the default (6) back and watch whether they return
        if (age <= 25000) {
            if (!maxWantedCapped_) {
                iv::Call<void>(0x5D622498u, 0);
                maxWantedCapped_ = true;
                GCIV_LOG("NetActivation: max wanted level capped to 0");
            }
        } else if (maxWantedCapped_) {
            iv::Call<void>(0x5D622498u, 6);
            maxWantedCapped_ = false;
            GCIV_LOG("NetActivation: max wanted level restored to 6");
            return;
        }
        if (age > 25000) return;
        uint32_t w = 0;
        iv::StoreWantedLevel(iv::GetPlayerId(), &w);
        if (w <= baseWanted_) return;
        iv::ClearWantedLevel(iv::GetPlayerId());
        if (baseWanted_ > 0) {
            iv::AlterWantedLevelNoDrop(iv::GetPlayerId(), baseWanted_);
            iv::ApplyWantedLevelChangeNow(iv::GetPlayerId());
        }
        GCIV_LOG("NetActivation: wanted %u -> %u cleared at t+%ums", w, baseWanted_, age);
    }

    // 0x48D7B0 is a tiny getter, `mov ax,[ecx+0xC]; ret`, that the engine calls with a null `this` when
    // a ped has no network object (crashed after shooting a cop, read of 0xC). Rewrite it in place
    // (the 16 byte slot is int3 padded) to return 0xFFFF for a null this.
    void PatchNullNetObjGetter() {
        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
        uint8_t* fn = reinterpret_cast<uint8_t*>(base + (0x48D7B0u - 0x400000u));
        static const uint8_t orig[] = { 0x66, 0x8B, 0x41, 0x0C, 0xC3 };
        static const uint8_t patch[] = { 0x85, 0xC9, 0x75, 0x05, 0x66, 0xB8, 0xFF, 0xFF, 0xC3,
                                         0x66, 0x8B, 0x41, 0x0C, 0xC3 };
        if (memcmp(fn, patch, sizeof(patch)) == 0) return;
        bool padOk = true;
        for (size_t i = sizeof(orig); i < 16; ++i) if (fn[i] != 0xCC) padOk = false;
        if (memcmp(fn, orig, sizeof(orig)) != 0 || !padOk) {
            GCIV_LOG("NetActivation: net object getter at 0x48D7B0 does not match, not patched");
            return;
        }
        DWORD oldProt = 0;
        if (!VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &oldProt)) return;
        memcpy(fn, patch, sizeof(patch));
        DWORD dummy = 0;
        VirtualProtect(fn, 16, oldProt, &dummy);
        FlushInstructionCache(GetCurrentProcess(), fn, 16);
        GCIV_LOG("NetActivation: null guard installed on net object getter 0x48D7B0");
    }

    // Debug: detour CWanted::SetWantedLevelCore (RVA 0x60C500, thiscall, 4 stack args: crime/ctx, level,
    // x, sendEvent) to log who applies which level. The 10 byte prologue has no relative operands so
    // it is copied verbatim into a trampoline.
    void HookWantedCore() {
#ifdef GCIV_DEBUG
        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
        uint8_t* fn = reinterpret_cast<uint8_t*>(base + 0x60C500u);
        static const uint8_t orig[10] = { 0x53, 0x8B, 0x5C, 0x24, 0x08, 0x55, 0x8B, 0x6C, 0x24, 0x10 };
        if (memcmp(fn, orig, sizeof(orig)) != 0) {
            GCIV_LOG("NetActivation: wanted core at 0x60C500 does not match, not hooked");
            return;
        }
        uint8_t* tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!tramp) return;
        memcpy(tramp, orig, sizeof(orig));
        tramp[10] = 0xE9;
        *reinterpret_cast<int32_t*>(tramp + 11) = static_cast<int32_t>((fn + 10) - (tramp + 15));
        gcWantedTramp = tramp;
        gcWantedBase = base;
        gcLogWantedFn = reinterpret_cast<void*>(&GcLogWanted);
        DWORD oldProt = 0;
        if (!VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &oldProt)) return;
        fn[0] = 0xE9;
        *reinterpret_cast<int32_t*>(fn + 1) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(&GcWantedStub) - (fn + 5));
        for (int i = 5; i < 10; ++i) fn[i] = 0x90;
        DWORD dummy = 0;
        VirtualProtect(fn, 16, oldProt, &dummy);
        FlushInstructionCache(GetCurrentProcess(), fn, 16);
        GCIV_LOG("NetActivation: wanted core hook installed");
#endif
    }

    // Debug probe: once the session is up, spawn a ped and a car and log whether they get engine
    // netIds (everything that existed before the session reads 0).
    void ProbeNewEntities() {
#ifdef GCIV_DEBUG
        if (probe_ == Probe::Done || stage_ != Stage::Finished) return;
        const uint32_t now = GetTickCount();
        if (probe_ == Probe::Idle) {
            probeAt_ = now;
            probe_ = Probe::Wait;
            return;
        }
        if (probe_ == Probe::Wait) {
            if (now - probeAt_ < 3000) return;
            iv::RequestModel(iv::Models::MultiplayerMale());
            iv::RequestModel(iv::Models::DefaultFallbackCar());
            probeAt_ = now;
            probe_ = Probe::Load;
            return;
        }
        if (probe_ == Probe::Load) {
            const bool ready = iv::HasModelLoaded(iv::Models::MultiplayerMale()) &&
                               iv::HasModelLoaded(iv::Models::DefaultFallbackCar());
            if (!ready && now - probeAt_ < 8000) return;
            if (!ready) { GCIV_LOG("NetActivation: probe models did not load"); probe_ = Probe::Done; return; }
            float x, y, z;
            iv::GetOffsetFromCharInWorldCoords(iv::GetLocalPlayerPed(), 4.0f, 4.0f, 0.5f, &x, &y, &z);
            iv::CreateChar(4, iv::Models::MultiplayerMale(), x, y, z, &probePed_, true);
            iv::CreateCar(iv::Models::DefaultFallbackCar(), x + 6.0f, y, z, &probeVeh_, true);
            LogProbeIds("spawned");
            probeAt_ = now;
            probe_ = Probe::Check;
            return;
        }
        if (probe_ == Probe::Check) {
            if (now - probeAt_ < 1500) return;
            LogProbeIds("+1.5s");
            iv::DeleteChar(&probePed_);
            iv::DeleteCar(&probeVeh_);
            probe_ = Probe::Done;
        }
#endif
    }

    void LogProbeIds(const char* when) {
        uint32_t pedId = 0xFFFFFFFFu, vehId = 0xFFFFFFFFu;
        iv::GetNetworkIdFromPed(probePed_, &pedId);
        iv::Call<void>(0x1BC70617u, probeVeh_, &vehId);
        GCIV_LOG("NetActivation: probe %s ped=%d netId=%u veh=%d netId=%u", when, probePed_, pedId, probeVeh_, vehId);
    }

    // On disk the host implementation (0x47A670 and the fn it ends in) is packed, so dump it
    // as it is in memory and read it offline with r2.
    void DumpHostCode() {
#ifdef GCIV_DEBUG
        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
        const uint32_t vas[] = { 0x48D700u, 0x48D900u };
        for (uint32_t va : vas) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(base + (va - 0x400000));
            char line[0x200 * 2 + 1];
            for (int i = 0; i < 0x200; ++i) std::snprintf(line + i * 2, 3, "%02x", p[i]);
            GCIV_DBG("HOSTCODE va=0x%X %s", va, line);
        }
#endif
    }

    // host and start are async natives: *_PENDING stays true while the request runs.
    void PollSession() {
        if (stage_ == Stage::Idle || stage_ == Stage::Finished) return;
        const uint32_t now = GetTickCount();
        const bool starting = (stage_ == Stage::Starting);
        const bool pending = iv::Call<bool>(starting ? 0x7F853FF4u : 0x391E4575u);
        if (pending) {
            if (now - stageAt_ > 15000) {
                GCIV_LOG("NetActivation: %s still pending after 15s, giving up", starting ? "start session" : "host");
                stage_ = Stage::Finished;
            }
            return;
        }
        const bool ok = iv::Call<bool>(starting ? 0x5873667Bu : 0x1CA77E94u);
        GCIV_LOG("NetActivation: %s finished at t+%ums succeeded=%d", starting ? "start session" : "host",
                 now - stageAt_, ok ? 1 : 0);
        LogState(starting ? "after start session" : "after host");
        if (!starting && ok) {
            iv::Call<bool>(0x58802CE5u);
            stage_ = Stage::Starting;
            stageAt_ = now;
            GCIV_LOG("NetActivation: NETWORK_START_SESSION issued");
        } else {
            stage_ = Stage::Finished;
        }
    }

    void LogSession(const char* stage) {
        if (!sessionOk_) return;
        GCIV_LOG("NetActivation: %s sessionType=%u newSessionType=%u needRestart=%u",
                 stage, *sessionType_, *newSessionType_, static_cast<unsigned>(*needRestart_));
    }

    void LogState(const char* stage) {
        GCIV_LOG("NetActivation: %s running=%d session=%d started=%d gameMode=%d",
                 stage,
                 iv::Call<bool>(0x1CF773D4u) ? 1 : 0,
                 iv::Call<bool>(0x6E2B38F3u) ? 1 : 0,
                 iv::Call<bool>(0x65B83AFBu) ? 1 : 0,
                 static_cast<int>(iv::Call<int>(0x29A75D1Fu)));
    }

    struct Snap {
        bool running = false, session = false, started = false, loading = false, faded = false, exists = false;
        int gameMode = -1;
        iv::Ped ped = 0;
        float x = 0, y = 0, z = 0;
        uint32_t sType = 0, nType = 0, need = 0, wanted = 0;
    };

    volatile uint32_t* sessionType_ = nullptr;
    volatile uint32_t* newSessionType_ = nullptr;
    volatile uint8_t*  needRestart_ = nullptr;
    bool     sessionResolved_ = false;
    bool     sessionOk_ = false;
    uint32_t cleared_ = 0;
    enum class Probe { Idle, Wait, Load, Check, Done };
    Probe    probe_ = Probe::Idle;
    uint32_t probeAt_ = 0;
    uint32_t baseWanted_ = 0;
    bool     lateDumped_ = false;
    bool     maxWantedCapped_ = false;
    iv::Ped  probePed_ = 0;
    iv::Vehicle probeVeh_ = 0;
    enum class Stage { Idle, Hosting, Starting, Finished };
    Stage    stage_ = Stage::Idle;
    uint32_t stageAt_ = 0;
    bool     done_ = false;
    uint32_t activatedAt_ = 0;
    uint32_t lastTrace_ = 0;
    Snap     last_;
    bool     haveLast_ = false;
};

} // namespace gciv