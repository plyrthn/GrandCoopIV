#ifndef GCIV_PAYLOAD_DLL
#define GCIV_PAYLOAD_DLL
#endif

#include "capture.hpp"
#include "iv_hooks.hpp"
#include "clock.hpp"
#include "iv_natives.hpp"
#include "config.hpp"
#include "net_activation.hpp"
#include "crash_guard.hpp"
#include "net_client.hpp"
#include "char_studio.hpp"
#include "world_sync.hpp"
#include "world_sync_ext.hpp"
#include "partner_ride.hpp"
#include "hud_menu.hpp"
#include "../shared/protocol.hpp"
#include "../shared/loader_api.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

namespace gciv {

class GrandCoopIVPayload {
public:
    static GrandCoopIVPayload& Instance() {
        static GrandCoopIVPayload inst;
        return inst;
    }

    bool Init(const LoaderHostApi* api) {
        if (!IVHooks::Instance().AttachFromLoader(api)) {
            return false;
        }
        hostApi_            = *api;
        shuttingDown_.store(false);
        inTick_.store(false);
        wasConnected_       = false;
        hotReloadTriggered_ = false;
        lastTickMs_         = 0;

        GCIV_LOG("Payload: Grand Coop IV client initializing (hash=%08X%08X)...",
                 static_cast<uint32_t>(hostApi_.loadedPayloadHash >> 32),
                 static_cast<uint32_t>(hostApi_.loadedPayloadHash & 0xFFFFFFFFu));

        cfg_.Load();
        if (hostApi_.serverIp[0] != '\0') {
            cfg_.serverIp = hostApi_.serverIp;
        }
        if (hostApi_.serverPort != 0) {
            cfg_.serverPort = hostApi_.serverPort;
        }
        if (hostApi_.username[0] != '\0') {
            cfg_.username = ClientConfig::SanitizeUsername(hostApi_.username);
        }

        if (hostApi_.structSize >= offsetof(gciv::LoaderHostApi, pushToastFn) + sizeof(hostApi_.pushToastFn) &&
            hostApi_.pushToastFn) {
            hud_.SetToastForward([this](const std::string& msg) { hostApi_.pushToastFn(msg.c_str()); });
        }
        if (hostApi_.structSize >= offsetof(gciv::LoaderHostApi, uiHiddenPtr) + sizeof(hostApi_.uiHiddenPtr)) {
            hud_.SetUiHiddenOut(hostApi_.uiHiddenPtr);
        }
        // Vectored crash guard: registered once here, unregistered in Shutdown
        // so hot-reloading never leaves a dangling VEH pointer behind.
        TickCrashGuard::Instance().Register();

        auto toastCb = [this](const std::string& msg) {
            hud_.PushToast(msg);
        };
        studio_.SetToastCallback(toastCb);
        world_.SetToastCallback(toastCb);
        ride_.SetToastCallback(toastCb);
        world_.SetExplosionEchoCallback([this](float x, float y, float z, uint32_t t) {
            ride_.MarkEchoedExplosion(x, y, z, t);
        });
        hud_.SetOpenConnectMenuCallback([this]() {
            if (hostApi_.openLoaderConnectMenuFn) {
                hostApi_.openLoaderConnectMenuFn();
            }
        });

        initialized_ = true;
        Capture::SetDir(hostApi_.pluginsDir);

        if (hostApi_.autoConnectNow != 0) {
            uint8_t ep = static_cast<uint8_t>(IVHooks::Instance().GetCurrentEpisodeMemory());
            if (!net_.Connect(cfg_.serverIp, cfg_.serverPort, cfg_.username, ep)) {
                hud_.PushToast(net_.GetStatusText());
            }
        }

        GCIV_LOG("Payload: Grand Coop IV client ready (target=%s:%u user='%s').",
                 cfg_.serverIp.c_str(), cfg_.serverPort, cfg_.username.c_str());
        return true;
    }

#ifdef GCIV_DEBUG
    // one-off raw snapshot of live engine structs (local ped, another ped, a vehicle, network time) for layout work
    void DumpStructs() {
        std::string path = std::string(hostApi_.pluginsDir) + "GrandCoopIV_structs.bin";
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) return;
        auto rec = [&](const char* tag, const uint8_t* p, uint32_t size) {
            if (!p || size == 0 || size > 0x2000) return;
            uint32_t va = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));
            std::fwrite(tag, 1, 4, f);
            std::fwrite(&va, 4, 1, f);
            std::fwrite(&size, 4, 1, f);
            std::fwrite(p, 1, size, f);
            GCIV_LOG("[GCDBG] struct dump %.4s va=0x%08X size=0x%X", tag, va, size);
        };
        uint32_t sz = 0;
        iv::Ped me = iv::GetLocalPlayerPed();
        rec("PED0", IVHooks::Instance().PoolObject(false, me, &sz), sz);
        std::vector<int32_t> peds, vehs;
        IVHooks::Instance().GetRawPedHandles(peds);
        GCIV_LOG("[GCDBG] struct dump: me=%d rawPeds=%zu", me, peds.size());
        int amb = 0, other = 0;
        for (int32_t h : peds) {
            const bool a = IVHooks::Instance().IsPedAmbient(h);
            if (a && amb < 2) { rec("PED1", IVHooks::Instance().PoolObject(false, h, &sz), sz); ++amb; }
            else if (!a && other < 3) { rec("PEDN", IVHooks::Instance().PoolObject(false, h, &sz), sz); ++other; }
        }
        IVHooks::Instance().GetRawVehicleHandles(vehs);
        if (!vehs.empty()) rec("VEH0", IVHooks::Instance().PoolObject(true, vehs[0], &sz), sz);
        GCIV_LOG("[GCDBG] struct dump: exeBase=0x%X", static_cast<unsigned>(hostApi_.exeBase));
        if (!IsBadReadPtr(reinterpret_cast<const void*>(0x01E31FA8), 0x80)) rec("NTIM", reinterpret_cast<const uint8_t*>(0x01E31FA8), 0x80);
        std::fclose(f);
    }
#endif

    void OnTick() {
        if (!initialized_ || shuttingDown_.load()) return;
        if (inTick_.exchange(true)) return;

        // GuardedTick resets `armed` on both the normal path and after a caught
        // fault (the VEH longjmps back into it), so inTick_ is always cleared.
        TickCrashGuard::Instance().GuardedTick([this]() { TickBody(); });
        inTick_.store(false);
    }

    void TickBody() {
        uint32_t nowMs = NowMs();
        float dt = (lastTickMs_ == 0 || nowMs < lastTickMs_)
            ? 0.016f
            : Math::Clamp(static_cast<float>(nowMs - lastTickMs_) * 0.001f, 0.001f, 0.1f);
        lastTickMs_ = nowMs;

        // Always skip world/native work during loading screens or pause menu
        if (IVHooks::Instance().IsLoadscreenShown()) {
            return;
        }

        // Verify native table is live and player ped exists
        iv::Ped localPed = iv::GetLocalPlayerPed();
        if (!iv::DoesCharExist(localPed)) {
            return;
        }

        if (iv::IsPauseMenuActive()) {
            return;
        }

        // one-shot: force the engine's own network layer up in SP (config gated)
        IVHooks::Instance().SetTickPhase("net.Activate");
        netAct_.Tick(cfg_.enableNetworkLayer);
        netAct_.GuardRestart(cfg_.enableNetworkLayer);
        netAct_.Trace(cfg_.enableNetworkLayer);

        // Poll UDP network packets
        IVHooks::Instance().SetTickPhase("net.Poll");
        net_.Poll(nowMs, [this, nowMs](const PacketHeader& hdr, const uint8_t* data, size_t len) {
            HandlePacket(hdr, data, len, nowMs);
        });

        // Detect disconnect transition & clean up remote/partner state
        bool isConn = net_.IsConnected();
        if (wasConnected_ && !isConn) {
            world_.ResetAll();
            ride_.Reset();
            studio_.OnDisconnected();
            hud_.PushToast(net_.GetStatusText());
        }
        wasConnected_ = isConn;

#ifdef GCIV_DEBUG
        // local ground truth next to the packet capture, twice a second
        if (nowMs - dbgNoteMs_ >= 500 && isConn) {
            dbgNoteMs_ = nowMs;
            iv::Ped lp = iv::GetLocalPlayerPed();
            float x = 0, y = 0, z = 0, h = 0;
            uint32_t hp = 0, wep = 0;
            iv::GetCharCoordinates(lp, &x, &y, &z);
            iv::GetCharHeading(lp, &h);
            iv::GetCharHealth(lp, &hp);
            iv::GetCurrentCharWeapon(lp, &wep);
            char note[200];
            std::snprintf(note, sizeof(note), "LOCAL t=%u pos=%.2f,%.2f,%.2f hdg=%.1f hp=%u wep=%u inCar=%d aim=%d shoot=%d melee=%d dead=%d",
                          nowMs, x, y, z, h, hp, wep, iv::IsCharInAnyCar(lp) ? 1 : 0,
                          iv::IsPlayerTargettingAnything(iv::GetPlayerId()) ? 1 : 0, iv::IsCharShooting(lp) ? 1 : 0,
                          iv::IsCharInMeleeCombat(lp) ? 1 : 0, iv::IsCharDead(lp) ? 1 : 0);
            Capture::Note(note);
        }
        if (!dbgStructDumpDone_) {
            if (dbgFirstTickMs_ == 0) dbgFirstTickMs_ = nowMs;
            if (nowMs - dbgFirstTickMs_ > 15000) {
                dbgStructDumpDone_ = true;
                DumpStructs();
            }
        }
        // is the engine's own network layer alive at all in this single player session (read only)
        if (!dbgNetStateDone_ && nowMs - dbgFirstTickMs_ > 5000) {
            dbgNetStateDone_ = true;
            GCIV_DBG("[GCDBG] engine net state: gameRunning=%d available=%d session=%d linkConnected=%d connected=%d onlinePrivs=%d gameMode=%d pending=%d sessionStarted=%d",
                     iv::Call<bool>(0x1CF773D4u) ? 1 : 0, iv::Call<bool>(0x04E11812u) ? 1 : 0,
                     iv::Call<bool>(0x6E2B38F3u) ? 1 : 0, iv::Call<bool>(0x14332DE0u) ? 1 : 0,
                     iv::Call<bool>(0x43945A83u) ? 1 : 0, iv::Call<bool>(0x4B907716u) ? 1 : 0,
                     static_cast<int>(iv::Call<int>(0x29A75D1Fu)), iv::Call<bool>(0x7563071Du) ? 1 : 0,
                     iv::Call<bool>(0x65B83AFBu) ? 1 : 0);
        }
        // what do the engine network id natives return for peds in single player
        if (nowMs - dbgNetProbeMs_ >= 10000 && dbgNetProbeRounds_ < 6) {
            dbgNetProbeMs_ = nowMs;
            ++dbgNetProbeRounds_;
            std::vector<int32_t> peds;
            IVHooks::Instance().GetRawPedHandles(peds);
            int shown = 0;
            for (int32_t h : peds) {
                if (shown >= 6) break;
                IVHooks::Instance().SetTickPhase("probe.netid");
                uint32_t id = 0xFFFFFFFFu;
                iv::GetNetworkIdFromPed(h, &id);
                bool tracked = id != 0xFFFFFFFFu && iv::IsDamageTrackerActiveOnNetworkId(id);
                GCIV_DBG("[GCDBG] netid probe: ped=%d netId=%u damageTracker=%d", h, id, tracked ? 1 : 0);
                ++shown;
            }
            GCIV_DBG("[GCDBG] netid probe round %d done, peds=%zu", dbgNetProbeRounds_, peds.size());
        }
#endif

        // Tick subsystems
        IVHooks::Instance().SetTickPhase("studio.Tick");
        studio_.Tick(nowMs, isConn, net_.IsHost());
        IVHooks::Instance().SetTickPhase("world.Tick");
        world_.Tick(nowMs, dt, net_, studio_, cfg_);
        net_.FlushBundle();
        IVHooks::Instance().SetTickPhase("ride.Tick");
        ride_.Tick(nowMs, net_, world_);
        IVHooks::Instance().SetTickPhase("hud.Tick");
        hud_.Tick(nowMs, cfg_, net_, world_, ride_, studio_);
        IVHooks::Instance().SetTickPhase("idle");
    }

    void Shutdown() {
        if (!initialized_) return;
        shuttingDown_.store(true);
        Capture::Close();
        GCIV_LOG("Payload: Shutting down cleanly for unload/hot-reload...");

        // Remove the vectored handler BEFORE any teardown so a fault during
        // shutdown can never longjmp into state we are about to free.
        TickCrashGuard::Instance().Unregister();

        // Send Disconnect packet & close UDP socket cleanly
        net_.Shutdown();

        // Clean up game entities, blips, Clean World density multipliers, screen fades, and UI controls
        if (!IVHooks::Instance().IsLoadscreenShown()) {
            iv::Ped localPed = iv::GetLocalPlayerPed();
            if (iv::DoesCharExist(localPed)) {
                world_.ResetAll();
                ride_.Reset();
                studio_.OnDisconnected();
                hud_.Shutdown();
                iv::SetCarDensityMultiplier(1.0f);
                iv::SetRandomCarDensityMultiplier(1.0f);
                iv::SetParkedCarDensityMultiplier(1.0f);
                iv::SetPedDensityMultiplier(1.0f);
                iv::SetScenarioPedDensityMultiplier(1.0f, 1.0f);
                if (!iv::IsScreenFadedIn()) {
                    iv::DoScreenFadeIn(250);
                    iv::SetPlayerControl(iv::GetPlayerId(), true);
                }
            } else {
                ride_.Reset();
            }
        } else {
            ride_.Reset();
        }

        initialized_ = false;
        wasConnected_ = false;
        hotReloadTriggered_ = false;
        IVHooks::Instance().SetTickPhase("unloaded");
        GCIV_LOG("Payload: Shutdown complete.");
    }

    bool IsConnected() const {
        return initialized_ && net_.IsConnected();
    }

    bool IsMenuOpen() const {
        return initialized_ && hud_.IsMenuOpen();
    }

private:
    void HandlePacket(const PacketHeader& hdr, const uint8_t* data, size_t len, uint32_t nowMs) {
        MsgType type = static_cast<MsgType>(hdr.type);
        const uint32_t localId = net_.GetLocalPlayerId();
        const bool isHost = net_.IsHost();

        switch (type) {
            case MsgType::Bundle: {
                size_t off = 0;
                while (off + sizeof(BundleSubHeader) <= len) {
                    BundleSubHeader sh{};
                    std::memcpy(&sh, data + off, sizeof(sh));
                    off += sizeof(sh);
                    if (sh.len > len - off) break;
                    PacketHeader sub = hdr;
                    sub.type     = sh.type;
                    sub.senderId = sh.senderId;
                    if (static_cast<MsgType>(sh.type) != MsgType::Bundle) HandlePacket(sub, data + off, sh.len, nowMs);
                    off += sh.len;
                }
                break;
            }
            case MsgType::Welcome: {
                if (len < sizeof(WelcomePayload)) break;
                WelcomePayload w{};
                std::memcpy(&w, data, sizeof(w));
                char srv[49] = {};
                std::memcpy(srv, w.serverName, 48);
                std::string role = (w.isHost != 0 || w.playerId == w.hostPlayerId) ? "Mission Host" : "Co-op Partner";
                hud_.PushToast(std::string("Connected to ") + (srv[0] ? srv : "Grand Coop IV") + " as " + role);
                studio_.OnConnected(net_);
                break;
            }
            case MsgType::PlayerJoin: {
                if (len < sizeof(PlayerJoinPayload)) break;
                PlayerJoinPayload p{};
                std::memcpy(&p, data, sizeof(p));
                world_.OnPlayerJoin(p, localId);
                break;
            }
            case MsgType::PlayerLeave: {
                if (len < sizeof(PlayerLeavePayload)) break;
                PlayerLeavePayload p{};
                std::memcpy(&p, data, sizeof(p));
                world_.OnPlayerLeave(p.playerId);
                studio_.RemoveRemoteProfile(p.playerId);
                break;
            }
            case MsgType::RoleUpdate: {
                if (len < sizeof(RoleUpdatePayload)) break;
                RoleUpdatePayload r{};
                std::memcpy(&r, data, sizeof(r));
                char hname[33] = {};
                std::memcpy(hname, r.hostUsername, 32);
                world_.OnRoleUpdate(r.hostPlayerId);
                studio_.OnRoleChanged(r.hostPlayerId == localId);
                if (r.hostPlayerId == localId) {
                    hud_.PushToast("You are now the Mission Host!");
                } else {
                    hud_.PushToast(std::string("Mission Host is now ") + (hname[0] ? hname : "another player"));
                }
                break;
            }
            case MsgType::PlayerState: {
                if (len < sizeof(PlayerStatePayload)) break;
                PlayerStatePayload ps{};
                std::memcpy(&ps, data, sizeof(ps));
                world_.OnPlayerState(ps, localId, nowMs);
                break;
            }
            case MsgType::PlayerStateQ:
                world_.OnPlayerStateQ(data, len, hdr.senderId, localId, nowMs);
                break;
            case MsgType::WorldState: {
                if (len < sizeof(WorldStatePayload)) break;
                WorldStatePayload ws{};
                std::memcpy(&ws, data, sizeof(ws));
                world_.OnWorldState(ws, isHost, nowMs);
                break;
            }
            case MsgType::VehicleBatch: {
                constexpr size_t kVehHdr = offsetof(VehicleBatchPayload, vehicles);
                if (len < kVehHdr) break;
                VehicleBatchPayload vb{};
                std::memcpy(&vb, data, std::min(len, sizeof(vb)));
                if (vb.count > MAX_VEHICLES_PER_BATCH || len < BatchWireSize(vb)) break;
                world_.OnVehicleBatch(vb, hdr.senderId, localId, isHost, nowMs);
                break;
            }
            case MsgType::PedBatch: {
                constexpr size_t kPedHdr = offsetof(PedBatchPayload, peds);
                if (len < kPedHdr) break;
                PedBatchPayload pb{};
                std::memcpy(&pb, data, std::min(len, sizeof(pb)));
                if (pb.count > MAX_PEDS_PER_BATCH || len < BatchWireSize(pb)) break;
                world_.OnPedBatch(pb, isHost, nowMs);
                break;
            }
            case MsgType::BulletShot: {
                if (len < sizeof(BulletShotPayload)) break;
                BulletShotPayload bs{};
                std::memcpy(&bs, data, sizeof(bs));
                world_.OnBulletShot(bs, localId);
                break;
            }
            case MsgType::EntityDamage: {
                if (len < sizeof(EntityDamagePayload)) break;
                EntityDamagePayload dmg{};
                std::memcpy(&dmg, data, sizeof(dmg));
                world_.OnEntityDamage(dmg, isHost);
                break;
            }
            case MsgType::CoopCmd: {
                if (len < sizeof(CoopCmdPayload)) break;
                CoopCmdPayload cmd{};
                std::memcpy(&cmd, data, sizeof(cmd));
                ride_.OnCoopCmd(cmd, hdr.senderId, net_, world_, nowMs);
                break;
            }
            case MsgType::CutsceneEvent: {
                if (len < sizeof(CutsceneEventPayload)) break;
                CutsceneEventPayload ce{};
                std::memcpy(&ce, data, sizeof(ce));
                world_.OnCutsceneEvent(ce, isHost, cfg_, nowMs);
                break;
            }
            case MsgType::CharProfileData: {
                if (len < sizeof(CharProfilePayload)) break;
                CharProfilePayload cp{};
                std::memcpy(&cp, data, sizeof(cp));
                studio_.OnProfileData(cp, localId, isHost);
                break;
            }
            case MsgType::ClientUpdateNotify: {
                if (len < sizeof(ClientUpdateNotifyPayload)) break;
                ClientUpdateNotifyPayload notify{};
                std::memcpy(&notify, data, sizeof(notify));
                if (!hotReloadTriggered_ &&
                    notify.newPayloadHash != 0 &&
                    notify.newPayloadHash != hostApi_.loadedPayloadHash) {
                    hotReloadTriggered_ = true;
                    GCIV_LOG("Payload: ClientUpdateNotify received (newHash=%08X%08X curHash=%08X%08X size=%u chunks=%u)",
                             static_cast<uint32_t>(notify.newPayloadHash >> 32),
                             static_cast<uint32_t>(notify.newPayloadHash & 0xFFFFFFFFu),
                             static_cast<uint32_t>(hostApi_.loadedPayloadHash >> 32),
                             static_cast<uint32_t>(hostApi_.loadedPayloadHash & 0xFFFFFFFFu),
                             static_cast<unsigned>(notify.totalBytes),
                             static_cast<unsigned>(notify.totalChunks));
                    hud_.PushToast("Server updated Grand Coop IV - hot-reloading...");
                    if (hostApi_.requestHotReloadFn) {
                        hostApi_.requestHotReloadFn(notify.newPayloadHash, "Server pushed client update");
                    }
                }
                break;
            }
            case MsgType::Disconnect: {
                world_.ResetAll();
                ride_.Reset();
                studio_.OnDisconnected();
                hud_.PushToast("Disconnected by server.");
                break;
            }
            default:
                break;
        }
    }

    LoaderHostApi     hostApi_{};
    bool              initialized_        = false;
    std::atomic<bool> shuttingDown_{ false };
    std::atomic<bool> inTick_{ false };
    bool              dbgStructDumpDone_  = false;
    uint32_t          dbgFirstTickMs_     = 0;
    uint32_t          dbgNoteMs_          = 0;
    bool              dbgNetStateDone_    = false;
    bool              wasConnected_       = false;
    uint32_t          dbgNetProbeMs_      = 0;
    int               dbgNetProbeRounds_  = 0;
    bool              hotReloadTriggered_ = false;
    uint32_t          lastTickMs_         = 0;

    ClientConfig      cfg_;
    NetClient         net_;
    NetActivation     netAct_;
    CharStudio        studio_;
    WorldSync         world_;
    PartnerRide       ride_;
    HudMenu           hud_;
};

} // namespace gciv

extern "C" {

__declspec(dllexport) bool GCIV_Init(const gciv::LoaderHostApi* api) {
    return gciv::GrandCoopIVPayload::Instance().Init(api);
}

__declspec(dllexport) void GCIV_OnTick() {
    gciv::GrandCoopIVPayload::Instance().OnTick();
}

__declspec(dllexport) void GCIV_Shutdown() {
    gciv::GrandCoopIVPayload::Instance().Shutdown();
}

__declspec(dllexport) bool GCIV_IsConnected() {
    return gciv::GrandCoopIVPayload::Instance().IsConnected();
}

__declspec(dllexport) bool GCIV_IsMenuOpen() {
    return gciv::GrandCoopIVPayload::Instance().IsMenuOpen();
}

} // extern "C"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ulReason, LPVOID lpReserved) {
    (void)lpReserved;
    if (ulReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
    } else if (ulReason == DLL_PROCESS_DETACH) {
        // Safety net: if the DLL is unmapped without GCIV_Shutdown, never
        // leave a dangling vectored handler pointer behind.
        gciv::TickCrashGuard::Instance().UnregisterSilent();
    }
    return TRUE;
}
