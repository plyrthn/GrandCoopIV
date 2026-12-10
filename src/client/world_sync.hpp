#pragma once

#include "char_studio.hpp"
#include "config.hpp"
#include "interp.hpp"
#include "iv_natives.hpp"
#include "net_client.hpp"
#include "ui_style.hpp"
#include "world_sync_ext.hpp"
#include "../shared/protocol.hpp"
#include "../shared/sync_policies.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gciv {

namespace Math {

inline float Clamp(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float DistSq3D(float ax, float ay, float az, float bx, float by, float bz) {
    float dx = ax - bx, dy = ay - by, dz = az - bz;
    return dx * dx + dy * dy + dz * dz;
}

inline float Dist3D(float ax, float ay, float az, float bx, float by, float bz) {
    return std::sqrt(DistSq3D(ax, ay, az, bx, by, bz));
}

inline float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

inline float LerpAngleDeg(float a, float b, float t) {
    float diff = std::fmod(b - a + 540.0f, 360.0f) - 180.0f;
    return std::fmod(a + diff * t + 360.0f, 360.0f);
}

inline void QuatNormalize(float& x, float& y, float& z, float& w) {
    float len = std::sqrt(x * x + y * y + z * z + w * w);
    if (len < 1e-6f) {
        x = 0.0f; y = 0.0f; z = 0.0f; w = 1.0f;
        return;
    }
    float inv = 1.0f / len;
    x *= inv; y *= inv; z *= inv; w *= inv;
}

inline void QuatSlerp(float ax, float ay, float az, float aw,
                      float bx, float by, float bz, float bw,
                      float t,
                      float& ox, float& oy, float& oz, float& ow) {
    float dot = ax * bx + ay * by + az * bz + aw * bw;
    if (dot < 0.0f) {
        bx = -bx; by = -by; bz = -bz; bw = -bw;
        dot = -dot;
    }
    if (dot > 0.9995f) {
        ox = Lerp(ax, bx, t);
        oy = Lerp(ay, by, t);
        oz = Lerp(az, bz, t);
        ow = Lerp(aw, bw, t);
        QuatNormalize(ox, oy, oz, ow);
        return;
    }
    dot = Clamp(dot, -1.0f, 1.0f);
    float theta0 = std::acos(dot);
    float theta  = theta0 * t;
    float sinT   = std::sin(theta);
    float sinT0  = std::sin(theta0);
    float s0 = std::cos(theta) - dot * sinT / sinT0;
    float s1 = sinT / sinT0;
    ox = s0 * ax + s1 * bx;
    oy = s0 * ay + s1 * by;
    oz = s0 * az + s1 * bz;
    ow = s0 * aw + s1 * bw;
    QuatNormalize(ox, oy, oz, ow);
}

} // namespace Math

inline Interp::Pose PoseOf(const SyncedVehicleData& d) {
    Interp::Pose p;
    p.px = d.posX; p.py = d.posY; p.pz = d.posZ;
    p.vx = d.velX; p.vy = d.velY; p.vz = d.velZ;
    p.qx = d.qx; p.qy = d.qy; p.qz = d.qz; p.qw = d.qw;
    return p;
}
inline Interp::Pose PoseOf(const SyncedPedData& d) {
    Interp::Pose p;
    p.px = d.posX; p.py = d.posY; p.pz = d.posZ;
    p.vx = d.velX; p.vy = d.velY; p.vz = d.velZ;
    p.heading = d.heading;
    return p;
}
inline Interp::Pose PoseOf(const PlayerStatePayload& d) {
    Interp::Pose p;
    p.px = d.posX; p.py = d.posY; p.pz = d.posZ;
    p.vx = d.velX; p.vy = d.velY; p.vz = d.velZ;
    p.heading = d.heading;
    return p;
}

struct RemotePlayer {
    uint32_t           playerId = 0;
    std::string        username;
    bool               isHost = false;
    uint8_t            episode = 0;

    PlayerStatePayload state{};
    Interp::PoseBuffer buf;
    bool               hasState = false;
    uint32_t           lastStateMs = 0;

    iv::Ped            ped = 0;
    iv::Blip           blip = 0;
    uint32_t           spawnedModel = 0;
    uint32_t           streamingModel = 0;
    uint32_t           streamStartMs = 0;
    uint32_t           appliedProfileVer = 0;
    uint32_t           lastWeapon = 0;
    uint32_t           lastTaskMs = 0;
    uint8_t            aimMode = 0;   // 0 none, 1 aiming, 2 shooting, 3 melee
    uint32_t           shootUntilMs = 0;             // BulletShot-driven shoot window deadline
    float              shootX = 0, shootY = 0, shootZ = 0; // bullet end point to shoot at
    bool               collOff = false;
    float              dbgLastHeading = 0.0f;
    uint32_t           dbgLastHeadingMs = 0;
    ext::PlayerPoseRing poses;
    bool               lastCollisionRelaxed = false;
    bool               locoMoving = false;
    uint8_t            locoMode = 0;
};

struct SyncedVehicleEntry {
    uint32_t          netId = 0;
    SyncedVehicleData data{};
    Interp::PoseBuffer buf;
    uint32_t          lastRecvMs = 0;
    uint32_t          lastHpApplyMs = 0;
    iv::Vehicle       handle = 0;
    uint32_t          streamingModel = 0;
    uint32_t          streamStartMs = 0;
    bool              lastLightsOn = false;
    bool              lastEngineOn = false;
    bool              lastSirenOn = false;
    bool              lastOnFire = false;
    uint8_t           lastC1 = 255, lastC2 = 255, lastC3 = 255, lastC4 = 255;
    uint32_t          lastLightRefreshMs = 0;
    uint32_t          lastKnownHealth = 1000;
    ext::VehiclePoseRing poses;
};

struct SyncedPedEntry {
    uint32_t      netId = 0;
    SyncedPedData data{};
    Interp::PoseBuffer buf;
    uint32_t      lastRecvMs = 0;
    iv::Ped       handle = 0;
    uint32_t      streamingModel = 0;
    uint32_t      streamStartMs = 0;
    uint32_t      lastWeapon = 0;
    uint32_t      lastKnownHealth = 200;
    uint32_t      lastTaskMs = 0;
    uint32_t      dbgLastLogMs = 0;
    bool          hidden = false;
    uint32_t      lethalHitMs = 0;
    ext::PedPoseRing poses;
};

class WorldSync {
public:
    using ToastFn = std::function<void(const std::string&)>;
    using ExplosionEchoFn = std::function<void(float x, float y, float z, uint32_t nowMs)>;

    void SetToastCallback(ToastFn fn) { toastFn_ = std::move(fn); }
    void SetExplosionEchoCallback(ExplosionEchoFn fn) { explosionEchoFn_ = std::move(fn); }

    // true while any cutscene is on screen: our overlays (nametags, pill, toasts) stay hidden
    bool CutsceneUiHidden(uint32_t nowMs) {
        if (nowMs != cutsceneUiCheckMs_) {
            cutsceneUiCheckMs_ = nowMs;
            std::string name = IVHooks::Instance().GetCurrentCutsceneName();
            bool h = partnerInCutscene_ || hostCutsceneActive_ ||
                     (!name.empty() && iv::HasCutsceneLoaded() && !iv::HasCutsceneFinished());
            if (h != cutsceneUiHidden_) {
                cutsceneUiHidden_ = h;
                GCIV_DBG("[GCDBG] cutscene UI %s (name='%s' partnerIn=%d hostActive=%d)",
                         h ? "hidden" : "shown", name.c_str(), partnerInCutscene_ ? 1 : 0, hostCutsceneActive_ ? 1 : 0);
            }
        }
        return cutsceneUiHidden_;
    }

    void ResetAll() {
        CleanupRemotePlayers();
        CleanupPartnerEntities();
        CleanupSyncedBlips();
        hostVehHandleToNet_.clear();
        hostVehNetToHandle_.clear();
        hostVehOwners_.clear();
        hostWingmanNets_.clear();
        hostPedHandleToNet_.clear();
        hostPedNetToHandle_.clear();
        partnerDrivenNets_.clear();

        if (partnerInCutscene_) {
            iv::StopCutscene();
            iv::ClearCutscene();
            partnerInCutscene_ = false;
        }
        if (fadeRegroup_.active || !iv::IsScreenFadedIn()) {
            iv::DoScreenFadeIn(250);
            iv::SetPlayerControl(iv::GetPlayerId(), true);
            fadeRegroup_.active = false;
        }
        iv::SetCarDensityMultiplier(1.0f);
        iv::SetRandomCarDensityMultiplier(1.0f);
        iv::SetParkedCarDensityMultiplier(1.0f);
        iv::SetPedDensityMultiplier(1.0f);
        iv::SetScenarioPedDensityMultiplier(1.0f, 1.0f);
        hostCutsceneActive_ = false;
        hostCutsceneName_.clear();
        hasWorldState_ = false;
        iv::ReleaseWeather();
        iv::ReleaseTimeOfDay();
        radioHelper_.Reset();
        wantedGuard_.Clear();
    }

    // --- Roster Events ---
    void OnPlayerJoin(const PlayerJoinPayload& p, uint32_t localId) {
        if (p.playerId == 0 || p.playerId == localId) return;
        auto& rp = remotePlayers_[p.playerId];
        rp.playerId = p.playerId;
        char nameBuf[33] = {};
        std::memcpy(nameBuf, p.username, 32);
        rp.username = nameBuf[0] ? nameBuf : ("Player " + std::to_string(p.playerId));
        rp.isHost   = (p.isHost != 0);
        rp.episode  = p.episode;
        Notify(rp.username + " joined the co-op session.");
        GCIV_LOG("WorldSync: PlayerJoin id=%u name='%s' host=%d", rp.playerId, rp.username.c_str(), rp.isHost ? 1 : 0);
    }

    void OnPlayerLeave(uint32_t playerId) {
        auto it = remotePlayers_.find(playerId);
        if (it == remotePlayers_.end()) return;
        std::string name = it->second.username;
        DestroyRemotePlayerVisuals(it->second);
        remotePlayers_.erase(it);
        Notify(name + " left the session.");
    }

    void OnRoleUpdate(uint32_t newHostId) {
        for (auto& kv : remotePlayers_) {
            kv.second.isHost = (kv.first == newHostId);
            if (iv::DoesBlipExist(kv.second.blip)) {
                iv::ChangeBlipColour(kv.second.blip, kv.second.isHost ? 5 : 3);
            }
        }
        // Clear old partner-side caches if becoming Host
        if (newHostId != 0) {
            CleanupSyncedBlips();
        }
    }

    // --- Incoming Gameplay Packets ---
    void OnPlayerStateQ(const uint8_t* data, size_t len, uint32_t senderId, uint32_t localId, uint32_t nowMs) {
        if (len < sizeof(PlayerStateQPayload) || senderId == 0 || senderId == localId) return;
        PlayerStateQPayload q{};
        std::memcpy(&q, data, sizeof(q));
        const bool hasIds = (q.flags & QF_HAS_IDS) != 0;
        if (hasIds && len < sizeof(q) + PLAYER_Q_IDS_BYTES) return;
        auto it = remotePlayers_.find(senderId);
        const bool known = it != remotePlayers_.end() && it->second.hasState;
        if (!known && !hasIds) return;   // need the model and weapon before the first state
        PlayerStatePayload ps{};
        ps.playerId = senderId;
        ps.timestampMs = q.timestampMs;
        if (hasIds) {
            std::memcpy(&ps.modelHash, data + sizeof(q), 4);
            std::memcpy(&ps.weaponHash, data + sizeof(q) + 4, 4);
        } else {
            ps.modelHash = it->second.state.modelHash;
            ps.weaponHash = it->second.state.weaponHash;
        }
        ps.flags = q.flags & 0x7FFFu;
        ps.posX = q.posX; ps.posY = q.posY; ps.posZ = q.posZ;
        ps.velX = q.velX * 0.01f; ps.velY = q.velY * 0.01f; ps.velZ = q.velZ * 0.01f;
        ps.heading = DequantHeading(q.heading);
        ps.aimX = q.posX + q.aimX * 0.01f; ps.aimY = q.posY + q.aimY * 0.01f; ps.aimZ = q.posZ + q.aimZ * 0.01f;
        ps.health = q.health; ps.armor = q.armor;
        ps.vehNetId = q.vehNetId; ps.seatIndex = q.seatIndex; ps.episode = q.episode;
        ps.reserved = q.moveSpeed;
        OnPlayerState(ps, localId, nowMs);
    }

    void OnPlayerState(const PlayerStatePayload& ps, uint32_t localId, uint32_t nowMs) {
        if (ps.playerId == 0 || ps.playerId == localId) return;
        auto& rp = remotePlayers_[ps.playerId];
        if (rp.playerId == 0) {
            rp.playerId = ps.playerId;
            rp.username = "Player " + std::to_string(ps.playerId);
        }
        rp.state       = ps;
        rp.buf.Push(ps.timestampMs, nowMs, PoseOf(ps));
        rp.hasState    = true;
        rp.lastStateMs = nowMs;
        rp.episode     = ps.episode;

        ext::RemotePlayerPose pose{};
        pose.posX    = ps.posX;
        pose.posY    = ps.posY;
        pose.posZ    = ps.posZ;
        pose.velX    = ps.velX;
        pose.velY    = ps.velY;
        pose.velZ    = ps.velZ;
        pose.heading = ps.heading;
        rp.poses.PushStamped(pose, ps.timestampMs, nowMs);
    }

    void OnWorldState(const WorldStatePayload& ws, bool isHost, uint32_t nowMs) {
        if (isHost) return;
        lastWorldState_ = ws;
        hasWorldState_  = true;

        // weather: only when it differs, a forced weather every packet keeps restarting the blend
        uint32_t curW = 0;
        iv::GetCurrentWeather(&curW);
        if (curW != ws.weather) iv::ForceWeatherNow(ws.weather);

        // time of day: follow the host to the minute, across midnight too
        uint32_t curH = 0, curM = 0;
        iv::GetTimeOfDay(&curH, &curM);
        const int a = static_cast<int>(curH * 60 + curM), b = static_cast<int>(ws.hour) * 60 + static_cast<int>(ws.minute);
        int dm = std::abs(a - b);
        dm = std::min(dm, 1440 - dm);
        if (dm >= 1) iv::SetTimeOfDay(ws.hour, ws.minute);

        // Apply wanted level if different (guarded: never during cutscenes and
        // never right after a local clear, so stars do not flicker back)
        iv::Player pid = iv::GetPlayerId();
        uint32_t curWanted = 0;
        iv::StoreWantedLevel(pid, &curWanted);
        const bool inCutscene = hostCutsceneActive_ || partnerInCutscene_;
        if (wantedGuard_.ShouldApplyHostWanted(ws.wantedLevel,
                                               static_cast<uint8_t>(curWanted),
                                               inCutscene, nowMs)) {
            if (ws.wantedLevel == 0) {
                iv::ClearWantedLevel(pid);
            } else {
                iv::AlterWantedLevelNoDrop(pid, ws.wantedLevel);
                iv::ApplyWantedLevelChangeNow(pid);
            }
        }

        // Sync mission blips cleanly
        SyncPartnerMissionBlips(ws);
    }

    void OnVehicleBatch(const VehicleBatchPayload& batch, uint32_t senderId, uint32_t localId, bool isHost, uint32_t nowMs) {
        uint8_t cnt = std::min<uint8_t>(batch.count, MAX_VEHICLES_PER_BATCH);

        if (isHost) {
            // Host accepts non-snapshot updates ONLY for Partner-owned vehicles (Wingman / Partner-driven cars)
            if (batch.isFullSnapshot != 0 || senderId == localId) return;
            for (uint8_t i = 0; i < cnt; ++i) {
                const auto& vd = batch.vehicles[i];
                if (vd.netId == 0) continue;
                hostVehOwners_[vd.netId] = senderId;
                auto& entry = partnerVehicles_[vd.netId];
                entry.netId      = vd.netId;
                entry.data       = vd;
                entry.data.ownerPlayerId = senderId;
                entry.buf.Push(batch.timestampMs, nowMs, PoseOf(vd));
                entry.lastRecvMs = nowMs;
                PushVehiclePose(entry, vd, batch.timestampMs, nowMs);
                auto hit = hostVehNetToHandle_.find(vd.netId);
                if (hit != hostVehNetToHandle_.end() && iv::DoesVehicleExist(hit->second)) {
                    entry.handle = hit->second;
                }
            }
            return;
        }

        // Partner mode: ingest authoritative Host vehicles (and other Partners' driven vehicles)
        for (uint8_t i = 0; i < cnt; ++i) {
            const auto& vd = batch.vehicles[i];
            if (vd.netId == 0) continue;
            auto& entry = partnerVehicles_[vd.netId];
            entry.netId      = vd.netId;
            entry.data       = vd;
            entry.buf.Push(batch.timestampMs, nowMs, PoseOf(vd));
            entry.lastRecvMs = nowMs;
            PushVehiclePose(entry, vd, batch.timestampMs, nowMs);
        }
    }

    void OnPedBatch(const PedBatchPayload& batch, bool isHost, uint32_t nowMs) {
        if (isHost) return;
        uint8_t cnt = std::min<uint8_t>(batch.count, MAX_PEDS_PER_BATCH);
        for (uint8_t i = 0; i < cnt; ++i) {
            const auto& pd = batch.peds[i];
            if (pd.netId == 0) continue;
            auto& entry = partnerPeds_[pd.netId];
            entry.netId      = pd.netId;
            entry.data       = pd;
            entry.buf.Push(batch.timestampMs, nowMs, PoseOf(pd));
            entry.lastRecvMs = nowMs;
            PushPedPose(entry, pd, batch.timestampMs, nowMs);
        }
    }

    void OnBulletShot(const BulletShotPayload& bs, uint32_t localId) {
        if (bs.shooterPlayerId == localId) return;
        if (++dbgBulletsRecv_ <= 20 || dbgBulletsRecv_ % 50 == 0) {
            GCIV_DBG("[GCDBG] remote bullet #%u from player %u fired locally", dbgBulletsRecv_, bs.shooterPlayerId);
        }
        iv::FireSingleBullet(bs.fromX, bs.fromY, bs.fromZ, bs.toX, bs.toY, bs.toZ, 1);

        // a received shot is the shoot signal for that player's ped: open a brief
        // shoot-at-coord window aimed at the bullet's end point
        auto it = remotePlayers_.find(bs.shooterPlayerId);
        if (it != remotePlayers_.end()) {
            RemotePlayer& rp = it->second;
            rp.shootUntilMs = NowMs() + 300;
            rp.shootX = bs.toX; rp.shootY = bs.toY; rp.shootZ = bs.toZ;
        }
    }

    void OnEntityDamage(const EntityDamagePayload& dmg, bool isHost) {
        if (!isHost || dmg.targetNetId == 0 || dmg.damage <= 0) return;

        if (dmg.isVehicle) {
            auto it = hostVehNetToHandle_.find(dmg.targetNetId);
            if (it != hostVehNetToHandle_.end() && iv::DoesVehicleExist(it->second)) {
                iv::Vehicle v = it->second;
                uint32_t curHp = 0;
                iv::GetCarHealth(v, &curHp);
                int newHp = static_cast<int>(curHp) - static_cast<int>(dmg.damage);
                if (newHp <= 0) {
                    iv::SetCarHealth(v, 0);
                    iv::ExplodeCar(v, true, false);
                } else {
                    iv::SetCarHealth(v, static_cast<uint32_t>(newHp));
                }
            }
        } else {
            auto it = hostPedNetToHandle_.find(dmg.targetNetId);
            if (it != hostPedNetToHandle_.end() && iv::DoesCharExist(it->second)) {
                iv::Ped p = it->second;
                if (!iv::IsCharDead(p)) {
                    uint32_t hitPts = static_cast<uint32_t>(std::max<int16_t>(dmg.damage, 1));
                    if (dmg.isHeadshot) hitPts = std::max<uint32_t>(hitPts, 200u);
                    iv::DamageChar(p, hitPts, false);
                }
            }
        }
    }

    void OnCutsceneEvent(const CutsceneEventPayload& ce, bool isHost, const ClientConfig& cfg, uint32_t nowMs) {
        if (isHost) return;
        if (ce.active != 0) {
            if (!cfg.cutsceneSync) return;
            char nameBuf[49] = {};
            std::memcpy(nameBuf, ce.cutsceneName, 48);
            if (nameBuf[0] == '\0') return;
            // cutscene names are printable ASCII; drop anything else so a corrupt or
            // hostile packet can't feed a bad string into the cutscene natives
            for (char* c = nameBuf; *c; ++c) {
                unsigned char u = static_cast<unsigned char>(*c);
                if (u < 0x20 || u > 0x7E) {
                    GCIV_LOG("WorldSync: dropping cutscene event, non-printable name");
                    return;
                }
            }
            GCIV_LOG("WorldSync: Starting synced cutscene '%s'", nameBuf);
            GCIV_DBG("[GCDBG] cutscene start: partnerIn=%d loaded=%d finished=%d curName='%s'",
                     partnerInCutscene_ ? 1 : 0, iv::HasCutsceneLoaded() ? 1 : 0, iv::HasCutsceneFinished() ? 1 : 0,
                     IVHooks::Instance().GetCurrentCutsceneName().c_str());
            IVHooks::Instance().SetTickPhase("cutscene.MakeSafe");
            iv::MakePlayerSafeForCutscene(iv::GetPlayerId());
            IVHooks::Instance().SetTickPhase("cutscene.Init");
            iv::InitCutscene(nameBuf);
            IVHooks::Instance().SetTickPhase("cutscene.Start");
            iv::StartCutsceneNow(nameBuf);
            IVHooks::Instance().SetTickPhase("world.Tick");
            GCIV_DBG("[GCDBG] cutscene start returned ok '%s'", nameBuf);
            partnerInCutscene_ = true;
            Notify(std::string("Cutscene synced: ") + nameBuf);
        } else {
            if (partnerInCutscene_) {
                iv::StopCutscene();
                iv::ClearCutscene();
                partnerInCutscene_ = false;
            }
            if (cfg.autoFollowHost) {
                BeginFadeRegroup(ce.posX, ce.posY, ce.posZ,
                                 ce.hostInVehicle != 0 ? ce.hostVehNetId : 0,
                                 ce.freeSeatIndex, nowMs);
            }
        }
    }

    // Smooth fade regroup (with hard 2.5s timeout so screen NEVER stays faded out)
    void BeginFadeRegroup(float x, float y, float z, uint32_t vehNetId, int8_t seatIdx, uint32_t nowMs) {
        fadeRegroup_.active    = true;
        fadeRegroup_.stage     = 0;
        fadeRegroup_.startMs   = nowMs;
        fadeRegroup_.x         = x;
        fadeRegroup_.y         = y;
        fadeRegroup_.z         = z;
        fadeRegroup_.vehNetId  = vehNetId;
        fadeRegroup_.seatIndex = seatIdx;
        iv::DoScreenFadeOut(250);
    }

    // --- Main Per-Tick Update ---
    void Tick(uint32_t nowMs, float dt, NetClient& net, CharStudio& studio, const ClientConfig& cfg) {
        if (!net.IsConnected()) return;

        iv::Ped localPed = iv::GetLocalPlayerPed();
        if (!iv::DoesCharExist(localPed)) return;

        const bool isHost = net.IsHost();
        physicsVehSync_ = cfg.physicsVehicleSync;

        // 1. Update smooth fade regroup state machine (if active)
        TickFadeRegroup(nowMs, localPed);

        // 2. Broadcast local player state at 40 Hz
        if (nowMs - lastPlayerSendMs_ >= 25) {
            lastPlayerSendMs_ = nowMs;
            SendLocalPlayerState(nowMs, localPed, net, isHost);
        }

        // 3. Replicate local gunshots as BulletShot events (throttled ~12 Hz)
        if (iv::IsCharShooting(localPed) && (nowMs - lastShotSentMs_ >= 80)) {
            lastShotSentMs_ = nowMs;
            SendLocalBulletShot(localPed, net);
        }

        // 4. Update all remote players & floating nametags
        UpdateRemotePlayers(nowMs, dt, localPed, studio, isHost);

        // 5. Shared vehicle radio sync (Host and Partner)
        radioHelper_.TickSharedRadioSync(nowMs, localPed, net,
            [this, isHost](iv::Vehicle veh) { return GetNetIdForLocalVehicle(veh, isHost); });

        // 6. Role-specific world sync
        if (isHost) {
            TickHost(nowMs, dt, localPed, net);
        } else {
            TickPartner(nowMs, dt, localPed, net, cfg);
        }
    }

    // --- Accessors for PartnerRide & HudMenu ---
    iv::Vehicle GetLocalVehicleByNetId(uint32_t netId, bool isHost) const {
        if (netId == 0) return 0;
        if (isHost) {
            auto it = hostVehNetToHandle_.find(netId);
            if (it != hostVehNetToHandle_.end() && iv::DoesVehicleExist(it->second)) return it->second;
        }
        auto pit = partnerVehicles_.find(netId);
        if (pit != partnerVehicles_.end() && iv::DoesVehicleExist(pit->second.handle)) return pit->second.handle;
        return 0;
    }

    uint32_t GetNetIdForLocalVehicle(iv::Vehicle veh, bool isHost) const {
        if (veh == 0) return 0;
        if (isHost) {
            auto it = hostVehHandleToNet_.find(veh);
            if (it != hostVehHandleToNet_.end()) return it->second;
        }
        for (const auto& kv : partnerVehicles_) {
            if (kv.second.handle == veh) return kv.first;
        }
        return 0;
    }

    // Register a Host-spawned Wingman vehicle so it gets prioritized in VehicleBatch
    uint32_t RegisterHostWingmanVehicle(iv::Vehicle veh, uint32_t ownerPlayerId) {
        if (!iv::DoesVehicleExist(veh)) return 0;
        uint32_t netId = AllocateHostVehNetId(veh);
        hostVehOwners_[netId] = ownerPlayerId;
        hostWingmanNets_.insert(netId);
        return netId;
    }

    const RemotePlayer* GetHostRemotePlayer() const {
        for (const auto& kv : remotePlayers_) {
            if (kv.second.isHost) return &kv.second;
        }
        return nullptr;
    }

    const std::unordered_map<uint32_t, RemotePlayer>& GetRemotePlayers() const { return remotePlayers_; }
    const WorldStatePayload& GetLastWorldState() const { return lastWorldState_; }
    bool HasWorldState() const { return hasWorldState_; }

    // True while any story cutscene is running (host-driven, partner-driven,
    // or a local cutscene that has loaded but not finished). The HUD uses this
    // to hide co-op elements over cutscenes.
    bool IsCutsceneActive() const {
        return hostCutsceneActive_ || partnerInCutscene_ ||
               (iv::HasCutsceneLoaded() && !iv::HasCutsceneFinished());
    }

    size_t GetSyncedVehicleCount(bool isHost) const {
        return isHost ? hostVehNetToHandle_.size() : partnerVehicles_.size();
    }
    size_t GetSyncedPedCount(bool isHost) const {
        return isHost ? hostPedNetToHandle_.size() : partnerPeds_.size();
    }

    // --- Clear-wanted broadcast & extended CoopCmd dispatch ---
    void ClearWantedAll(NetClient& net, uint32_t nowMs) {
        ext::BroadcastClearWanted(net, nowMs, wantedGuard_);
    }

    void OnCoopCmdExt(const CoopCmdPayload& cmd, uint32_t senderId, NetClient& net, uint32_t nowMs) {
        auto kind = static_cast<CoopCmdKind>(cmd.kind);
        switch (kind) {
            case CoopCmdKind::ClearWanted: {
                if (senderId == net.GetLocalPlayerId()) return;
                ext::OnClearWantedCmd(wantedGuard_, nowMs);
                break;
            }
            case CoopCmdKind::RadioSync: {
                if (senderId == net.GetLocalPlayerId()) return;
                bool isHost = net.IsHost();
                radioHelper_.OnRemoteStation(cmd.netId, cmd.flag,
                    [this, isHost](iv::Vehicle veh) { return GetNetIdForLocalVehicle(veh, isHost); },
                    nowMs);
                break;
            }
            default:
                break;
        }
    }

private:
    void Notify(const std::string& msg) {
        if (toastFn_) toastFn_(msg);
    }

    uint32_t AllocateHostVehNetId(iv::Vehicle veh) {
        auto it = hostVehHandleToNet_.find(veh);
        if (it != hostVehHandleToNet_.end()) return it->second;
        uint32_t id = nextNetId_++;
        hostVehHandleToNet_[veh] = id;
        hostVehNetToHandle_[id]  = veh;
        return id;
    }

    uint32_t AllocateHostPedNetId(iv::Ped ped) {
        auto it = hostPedHandleToNet_.find(ped);
        if (it != hostPedHandleToNet_.end()) return it->second;
        uint32_t id = nextNetId_++;
        hostPedHandleToNet_[ped] = id;
        hostPedNetToHandle_[id]  = ped;
        return id;
    }

    static void PushVehiclePose(SyncedVehicleEntry& e, const SyncedVehicleData& vd, uint32_t senderMs, uint32_t nowMs) {
        ext::VehiclePose vp{};
        vp.posX = vd.posX;
        vp.posY = vd.posY;
        vp.posZ = vd.posZ;
        vp.velX = vd.velX;
        vp.velY = vd.velY;
        vp.velZ = vd.velZ;
        vp.qx = vd.qx;
        vp.qy = vd.qy;
        vp.qz = vd.qz;
        vp.qw = vd.qw;
        e.poses.PushStamped(vp, senderMs, nowMs);
    }

    static void PushPedPose(SyncedPedEntry& e, const SyncedPedData& pd, uint32_t senderMs, uint32_t nowMs) {
        ext::PedPose pp{};
        pp.posX    = pd.posX;
        pp.posY    = pd.posY;
        pp.posZ    = pd.posZ;
        pp.velX    = pd.velX;
        pp.velY    = pd.velY;
        pp.velZ    = pd.velZ;
        pp.heading = pd.heading;
        e.poses.PushStamped(pp, senderMs, nowMs);
    }

    // Priority anchors for Host entity batches: the Host plus every connected
    // remote player, so sync priority follows where the humans actually are.
    void CollectPlayerAnchors(std::vector<policy::EntityPriorityRanker::PlayerAnchor>& out) const {
        out.clear();
        out.reserve(remotePlayers_.size() + 1);
        for (const auto& kv : remotePlayers_) {
            if (kv.second.hasState) {
                out.push_back({ kv.second.state.posX, kv.second.state.posY, kv.second.state.posZ });
            }
        }
    }

    void ComputeAimTarget(iv::Ped ped, float& outX, float& outY, float& outZ) {
        iv::Camera cam = 0;
        iv::GetGameCam(&cam);
        if (cam != 0) {
            float cx = 0, cy = 0, cz = 0;
            float rx = 0, ry = 0, rz = 0;
            iv::GetCamPos(cam, &cx, &cy, &cz);
            iv::GetCamRot(cam, &rx, &ry, &rz);
            constexpr float kD2R = 0.017453292519943295f;
            float p = rx * kD2R, y = rz * kD2R;
            float cp = std::cos(p);
            outX = cx + (-std::sin(y) * cp) * 60.0f;
            outY = cy + ( std::cos(y) * cp) * 60.0f;
            outZ = cz + ( std::sin(p))      * 60.0f;
            return;
        }
        iv::GetOffsetFromCharInWorldCoords(ped, 0.0f, 40.0f, 0.5f, &outX, &outY, &outZ);
    }

    static bool SamePlayerState(const PlayerStatePayload& a, const PlayerStatePayload& b) {
        auto sq = [](float v) { return v * v; };
        if (a.flags != b.flags || a.weaponHash != b.weaponHash || a.modelHash != b.modelHash ||
            a.health != b.health || a.armor != b.armor || a.vehNetId != b.vehNetId || a.seatIndex != b.seatIndex)
            return false;
        if (sq(a.posX - b.posX) + sq(a.posY - b.posY) + sq(a.posZ - b.posZ) > 0.02f * 0.02f) return false;
        if (sq(a.velX - b.velX) + sq(a.velY - b.velY) + sq(a.velZ - b.velZ) > 0.05f * 0.05f) return false;
        float dh = std::fabs(a.heading - b.heading);
        if (dh > 180.0f) dh = 360.0f - dh;
        if (dh > 1.0f) return false;
        if ((b.flags & (PF_AIMING | PF_SHOOTING)) != 0 &&
            sq(a.aimX - b.aimX) + sq(a.aimY - b.aimY) + sq(a.aimZ - b.aimZ) > 0.1f * 0.1f) return false;
        return true;
    }

    void SendLocalPlayerState(uint32_t nowMs, iv::Ped localPed, NetClient& net, bool isHost) {
        PlayerStatePayload ps{};
        ps.playerId    = net.GetLocalPlayerId();
        ps.timestampMs = nowMs;

        iv::GetCharModel(localPed, &ps.modelHash);
        iv::GetCurrentCharWeapon(localPed, &ps.weaponHash);
        iv::GetCharCoordinates(localPed, &ps.posX, &ps.posY, &ps.posZ);
        iv::GetCharVelocity(localPed, &ps.velX, &ps.velY, &ps.velZ);
        iv::GetCharHeading(localPed, &ps.heading);
        ComputeAimTarget(localPed, ps.aimX, ps.aimY, ps.aimZ);

        uint32_t hp = 200, arm = 0;
        iv::GetCharHealth(localPed, &hp);
        iv::GetCharArmour(localPed, &arm);
        ps.health  = static_cast<int16_t>(std::min<uint32_t>(hp, 30000));
        ps.armor   = static_cast<int16_t>(std::min<uint32_t>(arm, 30000));
        ps.episode = static_cast<uint8_t>(IVHooks::Instance().GetCurrentEpisodeMemory());

        uint32_t flags = PF_NONE;
        if (iv::IsCharDead(localPed))         flags |= PF_DEAD;
        if (iv::IsCharDucking(localPed))      flags |= PF_DUCKING;
        if (iv::IsCharShooting(localPed))     flags |= PF_SHOOTING;
        if (iv::IsCharInAir(localPed))        flags |= PF_JUMPING;
        if (iv::IsCharInMeleeCombat(localPed))flags |= PF_MELEE;
        if (iv::IsPlayerTargettingAnything(iv::GetPlayerId())) flags |= PF_AIMING;
        else if ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0 && !iv::IsCharInAnyCar(localPed)) {
            uint32_t aw = 0;
            iv::GetCurrentCharWeapon(localPed, &aw);
            if (aw != 0) flags |= PF_AIMING;   // free aim does not always count as targetting
        }
        if (partnerInCutscene_ || hostCutsceneActive_) flags |= PF_IN_CUTSCENE;

        float speed = 0.0f;
        iv::GetCharSpeed(localPed, &speed);
        if (speed > 4.2f)      flags |= PF_ON_FOOT_SPRINT;
        else if (speed > 1.8f) flags |= PF_ON_FOOT_RUN;

        ps.vehNetId  = 0;
        ps.seatIndex = -1;
        if (iv::IsCharInAnyCar(localPed)) {
            flags |= PF_IN_VEHICLE;
            iv::Vehicle veh = 0;
            iv::StoreCarCharIsInNoSave(localPed, &veh);
            if (iv::DoesVehicleExist(veh)) {
                ps.vehNetId = isHost ? AllocateHostVehNetId(veh) : GetNetIdForLocalVehicle(veh, false);
                iv::Ped drv = 0;
                iv::GetDriverOfCar(veh, &drv);
                if (drv == localPed) {
                    ps.seatIndex = -1;
                } else {
                    uint32_t maxP = 0;
                    iv::GetMaximumNumberOfPassengers(veh, &maxP);
                    for (uint32_t s = 0; s < std::min<uint32_t>(maxP, 8); ++s) {
                        iv::Ped occ = 0;
                        iv::GetCharInCarPassengerSeat(veh, s, &occ);
                        if (occ == localPed) {
                            ps.seatIndex = static_cast<int8_t>(s);
                            break;
                        }
                    }
                }
            }
        }
        ps.flags = flags;

        // standing still sends a slow keepalive instead of 40 identical packets a second
        const bool moving = havePs_ && !SamePlayerState(lastPs_, ps);
        if (havePs_ && !moving && nowMs - lastPsSentMs_ < 250) return;
        const bool idsChanged = !havePs_ || ps.modelHash != lastPs_.modelHash || ps.weaponHash != lastPs_.weaponHash;
        lastPs_ = ps;
        havePs_ = true;
        lastPsSentMs_ = nowMs;

        PlayerStateQPayload q{};
        q.timestampMs = ps.timestampMs;
        q.posX = ps.posX; q.posY = ps.posY; q.posZ = ps.posZ;
        q.velX = QuantI16(ps.velX, 100.0f); q.velY = QuantI16(ps.velY, 100.0f); q.velZ = QuantI16(ps.velZ, 100.0f);
        q.heading = QuantHeading(ps.heading);
        q.aimX = QuantI16(ps.aimX - ps.posX, 100.0f);
        q.aimY = QuantI16(ps.aimY - ps.posY, 100.0f);
        q.aimZ = QuantI16(ps.aimZ - ps.posZ, 100.0f);
        q.flags = static_cast<uint16_t>(ps.flags & 0x7FFFu);
        q.health = ps.health; q.armor = ps.armor;
        q.vehNetId = ps.vehNetId; q.seatIndex = ps.seatIndex; q.episode = ps.episode;
        q.moveSpeed = static_cast<uint8_t>(std::min(255.0f, speed * 20.0f));
        const bool withIds = idsChanged || nowMs - lastIdsSentMs_ >= 1000;
        uint8_t buf[sizeof(q) + PLAYER_Q_IDS_BYTES];
        size_t len = sizeof(q);
        if (withIds) {
            q.flags |= QF_HAS_IDS;
            lastIdsSentMs_ = nowMs;
            std::memcpy(buf + sizeof(q), &ps.modelHash, 4);
            std::memcpy(buf + sizeof(q) + 4, &ps.weaponHash, 4);
            len += PLAYER_Q_IDS_BYTES;
        }
        std::memcpy(buf, &q, sizeof(q));
        net.QueueUnreliable(MsgType::PlayerStateQ, buf, len);
    }

    void SendLocalBulletShot(iv::Ped localPed, NetClient& net) {
        BulletShotPayload bs{};
        bs.shooterPlayerId = net.GetLocalPlayerId();
        iv::GetCurrentCharWeapon(localPed, &bs.weaponHash);
        iv::GetOffsetFromCharInWorldCoords(localPed, 0.15f, 0.65f, 0.45f, &bs.fromX, &bs.fromY, &bs.fromZ);
        ComputeAimTarget(localPed, bs.toX, bs.toY, bs.toZ);
        net.SendUnreliable(MsgType::BulletShot, bs);
    }

    // --- Remote Player Spawning, Smooth Interpolation & Nametags ---
    void UpdateRemotePlayers(uint32_t nowMs, float dt, iv::Ped localPed, CharStudio& studio, bool isHost) {
        (void)dt;
        float lx = 0, ly = 0, lz = 0;
        iv::GetCharCoordinates(localPed, &lx, &ly, &lz);

        for (auto& kv : remotePlayers_) {
            RemotePlayer& rp = kv.second;
            if (!rp.hasState) continue;

            // Desired model: custom MP character if Partner has enabled profile, else state.modelHash.
            // IMPORTANT: Never pass "player" (0x6F0783F5) to CreateChar for a remote ped: GTA IV's
            // CPlayerPed model expects CPlayerInfo wardrobe buffers and crashes in render memcpy
            // when spawned as an NPC ped (especially after local player switches to M_Y_Multiplayer).
            uint32_t profVer = 0;
            const CharProfilePayload* prof = studio.GetRemoteProfile(rp.playerId, &profVer);
            uint32_t desiredModel = rp.state.modelHash;
            bool useProfile = (prof != nullptr && !rp.isHost && prof->enabled != 0);
            if (useProfile) {
                desiredModel = CharStudio::ModelHashForProfile(*prof, rp.episode);
            }
            if (desiredModel == iv::Models::PLAYER_NIKO || desiredModel == iv::Joaat("player")) {
                uint32_t safeRep = 0;
                if (rp.episode == 1 && iv::IsModelInCdimage(iv::Joaat("ig_johnnybiker"))) {
                    safeRep = iv::Joaat("ig_johnnybiker");
                } else if (rp.episode == 2 && iv::IsModelInCdimage(iv::Joaat("ig_luis"))) {
                    safeRep = iv::Joaat("ig_luis");
                } else if (iv::IsModelInCdimage(iv::Joaat("ig_niko"))) {
                    safeRep = iv::Joaat("ig_niko");
                } else {
                    safeRep = iv::Models::MultiplayerMale();
                }
                desiredModel = safeRep;
            }
            if (desiredModel == 0 || !iv::IsModelInCdimage(desiredModel) || !iv::IsThisModelAPed(desiredModel)) {
                desiredModel = iv::Models::MultiplayerMale();
            }

            // Respawn remote ped if model changed or ped disappeared
            if (iv::DoesCharExist(rp.ped) && rp.spawnedModel != desiredModel) {
                DestroyRemotePlayerVisuals(rp);
            }

            if (!iv::DoesCharExist(rp.ped)) {
                if (rp.streamingModel != desiredModel) {
                    rp.streamingModel = desiredModel;
                    rp.streamStartMs  = nowMs;
                    iv::RequestModel(desiredModel);
                }
                if (!iv::HasModelLoaded(desiredModel)) {
                    if (nowMs >= rp.streamStartMs && (nowMs - rp.streamStartMs > 4000)) {
                        rp.streamingModel = iv::Models::MultiplayerMale();
                        rp.streamStartMs  = nowMs;
                        iv::RequestModel(rp.streamingModel);
                    }
                    continue;
                }
                iv::Ped ped = 0;
                iv::CreateChar(4, rp.streamingModel, rp.state.posX, rp.state.posY, rp.state.posZ, &ped, true);
                iv::MarkModelAsNoLongerNeeded(rp.streamingModel);
                rp.streamingModel = 0;
                if (!iv::DoesCharExist(ped)) continue;

                iv::SetCharDefaultComponentVariation(ped);
                iv::SetCharAsMissionChar(ped);
                iv::SetCharInvincible(ped, true);
                iv::SetCharProofs(ped, true, true, true, true, true);
                iv::SetBlockingOfNonTemporaryEvents(ped, true);
                iv::SetCharKeepTask(ped, true);
                iv::SetCharNeverTargetted(ped, true);
                iv::SetCharWillFlyThroughWindscreen(ped, false);
                iv::SetCharDropsWeaponsWhenDead(ped, false);
                iv::SetCharCantBeDraggedOut(ped, true);
                iv::SetCharRelationshipGroup(ped, 0);

                rp.ped               = ped;
                rp.spawnedModel      = desiredModel;
                rp.appliedProfileVer = 0;
                rp.lastWeapon        = 0;
                rp.lastCollisionRelaxed = false;

                iv::Blip b = 0;
                iv::AddBlipForChar(ped, &b);
                if (iv::DoesBlipExist(b)) {
                    iv::ChangeBlipColour(b, rp.isHost ? 5 : 3);
                    iv::ChangeBlipScale(b, 0.85f);
                    iv::ChangeBlipNameFromAscii(b, rp.username.c_str());
                    iv::SetBlipAsFriendly(b, true);
                    iv::SetBlipAsShortRange(b, false);
                    rp.blip = b;
                }
            }

            // Dirty-checked custom character variations
            if (useProfile && rp.appliedProfileVer != profVer) {
                CharStudio::ApplyProfileToPed(rp.ped, *prof);
                rp.appliedProfileVer = profVer;
            }

            // Weapon sync
            if (rp.state.weaponHash != rp.lastWeapon) {
                if (rp.state.weaponHash == 0) {
                    iv::SetCurrentCharWeapon(rp.ped, 0, true);
                } else {
                    if (!iv::HasCharGotWeapon(rp.ped, rp.state.weaponHash)) {
                        iv::GiveWeaponToChar(rp.ped, rp.state.weaponHash, 999, false);
                    }
                    iv::SetCurrentCharWeapon(rp.ped, rp.state.weaponHash, true);
                }
                rp.lastWeapon = rp.state.weaponHash;
            }

            // Vehicle vs on-foot sync
            bool seatedInSyncedVeh = false;
            if ((rp.state.flags & PF_IN_VEHICLE) != 0 && rp.state.vehNetId != 0) {
                iv::Vehicle v = GetLocalVehicleByNetId(rp.state.vehNetId, isHost);
                if (iv::DoesVehicleExist(v)) {
                    seatedInSyncedVeh = true;
                    if (!iv::IsCharInCar(rp.ped, v)) {
                        if (rp.state.seatIndex < 0) {
                            iv::WarpCharIntoCar(rp.ped, v);
                        } else {
                            iv::WarpCharIntoCarAsPassenger(rp.ped, v, static_cast<uint32_t>(rp.state.seatIndex));
                        }
                    }
                }
            }

            if (!seatedInSyncedVeh) {
                if (iv::IsCharInAnyCar(rp.ped)) {
                    iv::WarpCharFromCarToCoord(rp.ped, rp.state.posX, rp.state.posY, rp.state.posZ);
                }

                // Render-delayed interpolated pose from the snapshot ring
                ext::RemotePlayerPose target{};
                ext::RemotePlayerPose pa{}, pb{};
                float alpha = 0.0f, extrapSec = 0.0f;
                if (rp.poses.Sample(nowMs, pa, pb, alpha, extrapSec)) {
                    ext::BlendPlayerPose(pa, pb, alpha, extrapSec, target);
                } else {
                    target.posX    = rp.state.posX;
                    target.posY    = rp.state.posY;
                    target.posZ    = rp.state.posZ;
                    target.heading = rp.state.heading;
                }

                float cx = 0, cy = 0, cz = 0, ch = 0;
                iv::GetCharCoordinates(rp.ped, &cx, &cy, &cz);
                iv::GetCharHeading(rp.ped, &ch);
                float d = Math::Dist3D(cx, cy, cz, target.posX, target.posY, target.posZ);

                if (policy::ShouldTeleportSnap(cx - target.posX, cy - target.posY,
                                               cz - target.posZ, rp.poses.teleportSnapDist)) {
                    iv::SetCharCoordinatesNoOffset(rp.ped, target.posX, target.posY, target.posZ);
                    iv::SetCharHeading(rp.ped, target.heading);
                } else if (d > 0.01f) {
                    // the snapshot ring already interpolates, a second smoothing stage only adds lag
                    iv::SetCharCoordinatesNoOffset(rp.ped, target.posX, target.posY, target.posZ);
                    iv::SetCharHeading(rp.ped, target.heading);
                }

                // Ducking & combat/locomotion tasks (throttled to avoid animation reset)
                bool wantDuck = (rp.state.flags & PF_DUCKING) != 0;
                if (iv::IsCharDucking(rp.ped) != wantDuck) {
                    iv::SetCharDucking(rp.ped, wantDuck);
                }

                // aim and shoot tasks are long and only re-issued now and then: restarting them every few
                // frames kept resetting the raise-weapon animation so nothing ever showed. The shot signal
                // comes from BulletShot events; the PF_SHOOTING flag was too rare in practice to drive anything
                const bool shooting = (nowMs < rp.shootUntilMs);
                const bool aiming   = (rp.state.flags & PF_AIMING) != 0;
                const bool melee    = (rp.state.flags & PF_MELEE) != 0;
                const uint8_t wantMode = shooting ? 2 : (aiming ? 1 : (melee ? 3 : 0));
                if (wantMode != rp.aimMode || (wantMode != 0 && nowMs - rp.lastTaskMs >= 500)) {
                    const bool wasTasked = (rp.aimMode != 0);
                    rp.aimMode = wantMode;
                    rp.lastTaskMs = nowMs;
                    if (wantMode == 2) {
                        ++dbgRemoteShootTasks_;
                        iv::TaskShootAtCoord(rp.ped, rp.shootX, rp.shootY, rp.shootZ, 350, 3);
                    } else if (wantMode == 1) {
                        iv::TaskAimGunAtCoord(rp.ped, rp.state.aimX, rp.state.aimY, rp.state.aimZ, 1500);
                    } else if (wantMode == 3) {
                        // a null target handle could crash inside the native, so only fight a real nearby ped
                        float mx = 0, my = 0, mz = 0;
                        iv::GetCharCoordinates(rp.ped, &mx, &my, &mz);
                        iv::Ped target = 0;
                        float best = 4.0f;
                        auto consider = [&](iv::Ped c) {
                            if (c == 0 || c == rp.ped || !iv::DoesCharExist(c) || iv::IsCharDead(c)) return;
                            float cx = 0, cy = 0, cz = 0;
                            iv::GetCharCoordinates(c, &cx, &cy, &cz);
                            float d = Math::Dist3D(mx, my, mz, cx, cy, cz);
                            if (d < best) { best = d; target = c; }
                        };
                        for (const auto& kv : hostPedNetToHandle_) consider(kv.second);
                        for (const auto& kv : partnerPeds_) consider(kv.second.handle);
                        if (target != 0) iv::TaskCombat(rp.ped, target, 600, 1, 0);
                    } else if (wasTasked) {
                        iv::ClearCharTasks(rp.ped);
                    }
                } else if (wantMode == 0) {
                    // locomotion follows the measured speed (not the sender's run/sprint flags): the move state is
                    // picked from it, the lookahead point scales with it, and a stop clears the task so the idle
                    // animation plays instead of a ped walking in place toward its last point
                    // the sender's own ground speed when it sent one, else the velocity
                    const float velSp = std::sqrt(target.velX * target.velX + target.velY * target.velY);
                    const float sp = rp.state.reserved ? rp.state.reserved * 0.05f : velSp;
                    const bool wasMoving = rp.locoMoving;
                    const bool moving = wasMoving ? (sp > 0.35f) : (sp > 0.6f);
                    if (moving) {
                        const uint32_t mode = (sp < 1.9f) ? 2u : ((sp < 4.4f) ? 3u : 4u);
                        if (!wasMoving || mode != rp.locoMode || nowMs - rp.lastTaskMs >= 100) {
                            rp.lastTaskMs = nowMs;
                            rp.locoMode = static_cast<uint8_t>(mode);
                            const float look = std::max(0.5f, sp * 0.35f) / std::max(velSp, 0.01f);
                            iv::TaskGoStraightToCoord(rp.ped, target.posX + target.velX * look,
                                                      target.posY + target.velY * look,
                                                      target.posZ, mode, 400);
                        }
                    } else if (wasMoving) {
                        iv::ClearCharTasks(rp.ped);
                        rp.lastTaskMs = nowMs;
                    }
                    rp.locoMoving = moving;
                }
            }

            // Floating player nametag (within 80m)
            float px = 0, py = 0, pz = 0;
            iv::GetCharCoordinates(rp.ped, &px, &py, &pz);
            float distToLocal = Math::Dist3D(lx, ly, lz, px, py, pz);

            // Close-range on-foot collision relax: stop remote peds shoving the
            // local player. Native call only on transitions; collision is always
            // restored when moving apart or when either player enters a vehicle.
            bool relaxCollision = policy::CollisionAndDamageGuard::ShouldRelaxRemotePlayerCollision(
                distToLocal, (rp.state.flags & PF_IN_VEHICLE) != 0, iv::IsCharInAnyCar(localPed));
            if (relaxCollision != rp.lastCollisionRelaxed) {
                iv::SetCharCollision(rp.ped, !relaxCollision);
                rp.lastCollisionRelaxed = relaxCollision;
            }

            if (distToLocal < 80.0f && distToLocal > 0.4f && !CutsceneUiHidden(nowMs)) {
                float sx = 0, sy = 0;
                if (iv::WorldToScreen(px, py, pz + 1.15f, sx, sy)) {
                    DrawFloatingNametag(sx, sy, rp.username, rp.isHost, distToLocal);
                }
            }
        }
    }

    void DrawFloatingNametag(float sx, float sy, const std::string& name, bool isHost, float dist) {
        std::string label = isHost ? ("[HOST] " + name) : name;
        float w = Math::Clamp(0.012f + static_cast<float>(label.size()) * 0.0056f, 0.06f, 0.22f);
        float h = 0.022f;
        uint8_t alpha = (dist > 55.0f) ? static_cast<uint8_t>(Math::Clamp((80.0f - dist) / 25.0f, 0.2f, 1.0f) * 210.0f) : 210;

        ui::Rect(sx - w * 0.5f, sy - h * 0.5f, w, h, 0, 0, 0, static_cast<uint8_t>(alpha * 0.6f));
        const uint8_t plain[3] = { 140, 140, 140 };
        ui::Rect(sx - w * 0.5f, sy + h * 0.5f - 0.003f, w, 0.003f, isHost ? ui::Theme().accent : plain, alpha);
        ui::TextCentre(sx, sy - 0.009f, 0.18f, 0.28f, 255, 255, 255, alpha, label.c_str());
    }

    // --- HOST TICK ---
    void TickHost(uint32_t nowMs, float dt, iv::Ped localPed, NetClient& net) {
        // 1. Update Partner-owned vehicles smoothly on Host (e.g. Partner driving Wingman car)
        UpdateSyncedVehiclesKinematics(nowMs, dt, localPed, net.GetLocalPlayerId(), true);

        // 2. Broadcast WorldState at 2 Hz
        if (nowMs - lastWorldSendMs_ >= 500) {
            lastWorldSendMs_ = nowMs;
            SendHostWorldState(nowMs, net);
        }

        // 3. Broadcast VehicleBatch at 30 Hz
        if (nowMs - lastVehSendMs_ >= 33) {
            lastVehSendMs_ = nowMs;
            SendHostVehicleBatch(nowMs, localPed, net);
        }

        // 4. Broadcast PedBatch at 25 Hz
        if (nowMs - lastPedSendMs_ >= 40) {
            lastPedSendMs_ = nowMs;
            SendHostPedBatch(nowMs, localPed, net);
        }

        // 5. Cutscene start / stop monitor
        TickHostCutsceneMonitor(localPed, net);
    }

    void SendHostWorldState(uint32_t nowMs, NetClient& net) {
        WorldStatePayload ws{};
        ws.timestampMs = nowMs;
        uint32_t w = 0, h = 12, m = 0, wanted = 0;
        iv::GetCurrentWeather(&w);
        iv::GetTimeOfDay(&h, &m);
        iv::StoreWantedLevel(iv::GetPlayerId(), &wanted);
        ws.weather     = static_cast<uint8_t>(w);
        ws.hour        = static_cast<uint8_t>(h % 24);
        ws.minute      = static_cast<uint8_t>(m % 60);
        ws.wantedLevel = static_cast<uint8_t>(std::min<uint32_t>(wanted, 6));
        ws.episode     = static_cast<uint8_t>(IVHooks::Instance().GetCurrentEpisodeMemory());
        ws.inMission   = iv::GetMissionFlag() ? 1 : 0;

        std::string hint = ws.inMission ? "Story Mission Active" : "Free Roam";
        if (hostCutsceneActive_ && !hostCutsceneName_.empty()) {
            hint = "Cutscene: " + hostCutsceneName_;
        }
        std::strncpy(ws.missionHint, hint.c_str(), sizeof(ws.missionHint) - 1);

        // Collect active mission/objective blips (exclude our own remote player blips)
        std::unordered_set<iv::Blip> ownBlips;
        for (const auto& kv : remotePlayers_) {
            if (kv.second.blip != 0) ownBlips.insert(kv.second.blip);
        }

        uint8_t count = 0;
        static constexpr uint32_t kMissionSprites[] = { 0, 1, 8 };
        for (uint32_t sp : kMissionSprites) {
            iv::Blip b = iv::GetFirstBlipInfoId(sp);
            int guard = 0;
            while (iv::DoesBlipExist(b) && count < MAX_SYNCED_BLIPS && guard++ < 64) {
                if (ownBlips.find(b) == ownBlips.end() && iv::GetBlipInfoIdDisplay(b) != 0) {
                    Vec3Native pos{};
                    int32_t col = 0;
                    iv::GetBlipCoords(b, &pos);
                    iv::GetBlipColour(b, &col);
                    if (std::fabs(pos.x) > 0.1f || std::fabs(pos.y) > 0.1f) {
                        auto& dst = ws.blips[count++];
                        dst.x         = pos.x;
                        dst.y         = pos.y;
                        dst.z         = pos.z;
                        dst.color     = static_cast<uint8_t>(col & 0xFF);
                        dst.sprite    = static_cast<uint8_t>(iv::GetBlipSprite(b) & 0xFF);
                        dst.isMission = (ws.inMission || sp == 0) ? 1 : 0;
                    }
                }
                b = iv::GetNextBlipInfoId(sp);
            }
        }
        ws.blipCount = count;
        net.SendUnreliable(MsgType::WorldState, ws);
    }

    // distance to whichever player (host or partner) is closest, so cars and peds around a partner get streamed too
    float NearestPlayerDist(float hx, float hy, float hz, float x, float y, float z) const {
        float best = Math::Dist3D(hx, hy, hz, x, y, z);
        for (const auto& kv : remotePlayers_) {
            if (!kv.second.hasState) continue;
            best = std::min(best, Math::Dist3D(kv.second.state.posX, kv.second.state.posY, kv.second.state.posZ, x, y, z));
        }
        return best;
    }

    void SendHostVehicleBatch(uint32_t nowMs, iv::Ped localPed, NetClient& net) {
        // Prune dead/deleted handles from Host maps
        for (auto it = hostVehHandleToNet_.begin(); it != hostVehHandleToNet_.end();) {
            if (!iv::DoesVehicleExist(it->first)) {
                hostVehNetToHandle_.erase(it->second);
                hostVehOwners_.erase(it->second);
                hostWingmanNets_.erase(it->second);
                it = hostVehHandleToNet_.erase(it);
            } else {
                ++it;
            }
        }

        float hx = 0, hy = 0, hz = 0;
        iv::GetCharCoordinates(localPed, &hx, &hy, &hz);
        iv::Vehicle hostVeh = 0;
        if (iv::IsCharInAnyCar(localPed)) {
            iv::StoreCarCharIsInNoSave(localPed, &hostVeh);
        }

        // Priority anchors: Host + every connected remote player
        std::vector<policy::EntityPriorityRanker::PlayerAnchor> anchors;
        CollectPlayerAnchors(anchors);
        anchors.push_back({ hx, hy, hz });

        iv::GetAllVehicleHandles(tmpVehs_);
        struct Cand {
            iv::Vehicle veh;
            float       score;
            bool        isMission;
            bool        isWingman;
            uint32_t    netId;
        };
        std::vector<Cand> cands;
        cands.reserve(tmpVehs_.size());

        for (iv::Vehicle v : tmpVehs_) {
            float vx = 0, vy = 0, vz = 0;
            iv::GetCarCoordinates(v, &vx, &vy, &vz);
            float dHost = Math::Dist3D(hx, hy, hz, vx, vy, vz);
            uint32_t existingNet = 0;
            auto it = hostVehHandleToNet_.find(v);
            if (it != hostVehHandleToNet_.end()) existingNet = it->second;

            bool isWing = (existingNet != 0 && hostWingmanNets_.count(existingNet) > 0);
            bool isMiss = iv::IsCarAMissionCar(v);
            if (v != hostVeh && !isWing && !isMiss && dHost > 160.0f) continue;

            iv::Ped drv = 0;
            iv::GetDriverOfCar(v, &drv);
            uint32_t numPass = 0;
            iv::GetNumberOfPassengers(v, &numPass);
            bool occupied = iv::DoesCharExist(drv) || numPass > 0;

            float minDist = policy::EntityPriorityRanker::MinDistToPlayers(
                vx, vy, vz, anchors.data(), anchors.size());
            float score = policy::EntityPriorityRanker::ScoreVehicle(
                minDist, v == hostVeh, isWing, isMiss, occupied);
            cands.push_back({ v, score, isMiss, isWing, existingNet });
        }

        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score < b.score; });

        uint32_t curH = 12, curM = 0;
        iv::GetTimeOfDay(&curH, &curM);
        bool isNight = (curH >= 20 || curH < 6);

        auto SendVehicleBatch = [&](size_t begin, uint8_t fullSnapshot) {
            VehicleBatchPayload batch{};
            batch.timestampMs    = nowMs;
            batch.isFullSnapshot = fullSnapshot;

            uint8_t outCount = 0;
            for (size_t i = begin; i < cands.size() && outCount < MAX_VEHICLES_PER_BATCH; ++i) {
                const auto& c = cands[i];
                uint32_t netId = AllocateHostVehNetId(c.veh);
                uint32_t owner = 0;
                auto oit = hostVehOwners_.find(netId);
                if (oit != hostVehOwners_.end()) owner = oit->second;

                // If Host is driving it, Host owns it
                iv::Ped drv = 0;
                iv::GetDriverOfCar(c.veh, &drv);
                if (drv == localPed) {
                    owner = net.GetLocalPlayerId();
                }

                SyncedVehicleData& dst = batch.vehicles[outCount++];
                PackVehicleData(c.veh, netId, owner, c.isMission, c.isWingman, isNight, dst);
            }

            batch.count = outCount;
            net.QueueUnreliable(MsgType::VehicleBatch, &batch, BatchWireSize(batch));
        };

        // Batch 0: top candidates as the authoritative full snapshot.
        SendVehicleBatch(0, 1);
        // Batch 1: overflow candidates (if any) as a non-snapshot follow-up.
        if (cands.size() > MAX_VEHICLES_PER_BATCH) {
            SendVehicleBatch(MAX_VEHICLES_PER_BATCH, 0);
        }
    }

    void PackVehicleData(iv::Vehicle v, uint32_t netId, uint32_t ownerId,
                         bool isMission, bool isWingman, bool isNight, SyncedVehicleData& dst) {
        std::memset(&dst, 0, sizeof(dst));
        dst.netId         = netId;
        dst.ownerPlayerId = ownerId;
        iv::GetCarModel(v, &dst.modelHash);
        iv::GetCarCoordinates(v, &dst.posX, &dst.posY, &dst.posZ);

        Vec3Native vel{};
        iv::GetCarSpeedVector(v, &vel, false);
        dst.velX = vel.x;
        dst.velY = vel.y;
        dst.velZ = vel.z;

        iv::GetVehicleQuaternion(v, &dst.qx, &dst.qy, &dst.qz, &dst.qw);
        Math::QuatNormalize(dst.qx, dst.qy, dst.qz, dst.qw);

        int32_t c1 = 0, c2 = 0, c3 = 0, c4 = 0;
        iv::GetCarColours(v, &c1, &c2);
        iv::GetExtraCarColours(v, &c3, &c4);
        dst.color1 = static_cast<uint8_t>(c1 & 0xFF);
        dst.color2 = static_cast<uint8_t>(c2 & 0xFF);
        dst.color3 = static_cast<uint8_t>(c3 & 0xFF);
        dst.color4 = static_cast<uint8_t>(c4 & 0xFF);

        uint32_t maxP = 0;
        iv::GetMaximumNumberOfPassengers(v, &maxP);
        dst.seatCount    = static_cast<int8_t>(std::min<uint32_t>(maxP + 1, 16));
        dst.engineHealth = iv::GetEngineHealth(v);
    uint32_t bodyHp = 1000;
    iv::GetCarHealth(v, &bodyHp);
    dst.healthPct = static_cast<uint8_t>(std::clamp<uint32_t>((bodyHp * 255u + 500u) / 1000u, 1u, 255u));

        uint16_t flags = VF_NONE;
        iv::Ped drv = 0;
        iv::GetDriverOfCar(v, &drv);
        bool hasDriver = iv::DoesCharExist(drv);
        float speed = std::sqrt(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);

        if (hasDriver || speed > 0.5f) flags |= VF_ENGINE_ON;
        if (isNight && (hasDriver || speed > 0.5f)) flags |= VF_LIGHTS_ON;
        if (iv::IsCarSirenOn(v)) flags |= VF_SIREN_ON;
        uint32_t lockStatus = 0;
        iv::GetCarDoorLockStatus(v, &lockStatus);
        if (lockStatus >= 2) flags |= VF_DOORS_LOCKED;
        if (isMission) flags |= VF_MISSION_CAR;
        if (isWingman) flags |= VF_WINGMAN_CAR;
        if (iv::IsCarDead(v)) flags |= VF_DEAD;
        if (iv::IsCarOnFire(v)) flags |= VF_ON_FIRE;
        dst.flags = flags;
    }

    void SendHostPedBatch(uint32_t nowMs, iv::Ped localPed, NetClient& net) {
        for (auto it = hostPedHandleToNet_.begin(); it != hostPedHandleToNet_.end();) {
            if (!iv::DoesCharExist(it->first)) {
                hostPedNetToHandle_.erase(it->second);
                it = hostPedHandleToNet_.erase(it);
            } else {
                ++it;
            }
        }

        std::unordered_set<iv::Ped> skipPeds;
        skipPeds.insert(localPed);
        for (const auto& kv : remotePlayers_) {
            if (kv.second.ped != 0) skipPeds.insert(kv.second.ped);
        }

        float hx = 0, hy = 0, hz = 0;
        iv::GetCharCoordinates(localPed, &hx, &hy, &hz);

        // Priority anchors: Host + every connected remote player
        std::vector<policy::EntityPriorityRanker::PlayerAnchor> anchors;
        CollectPlayerAnchors(anchors);
        anchors.push_back({ hx, hy, hz });

        iv::GetAllPedHandles(tmpPeds_);
        struct Cand {
            iv::Ped ped;
            float   score;
            bool    inCombat;
            bool    shooting;
            uint32_t vehNet;
            int8_t  seat;
        };
        std::vector<Cand> cands;
        cands.reserve(tmpPeds_.size());

        for (iv::Ped p : tmpPeds_) {
            if (skipPeds.count(p)) continue;
            float px = 0, py = 0, pz = 0;
            iv::GetCharCoordinates(p, &px, &py, &pz);
            float dHost = Math::Dist3D(hx, hy, hz, px, py, pz);
            if (dHost > 95.0f) continue;

            bool combat   = iv::IsPedInCombat(p);
            bool shooting = iv::IsCharShooting(p);
            bool dead     = iv::IsCharDead(p);
            uint32_t wep  = 0;
            iv::GetCurrentCharWeapon(p, &wep);

            uint32_t vehNet = 0;
            int8_t seat = -1;
            if (iv::IsCharInAnyCar(p)) {
                iv::Vehicle v = 0;
                iv::StoreCarCharIsInNoSave(p, &v);
                auto vit = hostVehHandleToNet_.find(v);
                if (vit != hostVehHandleToNet_.end()) {
                    vehNet = vit->second;
                    iv::Ped drv = 0;
                    iv::GetDriverOfCar(v, &drv);
                    if (drv != p) {
                        uint32_t maxP = 0;
                        iv::GetMaximumNumberOfPassengers(v, &maxP);
                        for (uint32_t s = 0; s < std::min<uint32_t>(maxP, 8); ++s) {
                            iv::Ped occ = 0;
                            iv::GetCharInCarPassengerSeat(v, s, &occ);
                            if (occ == p) { seat = static_cast<int8_t>(s); break; }
                        }
                    }
                }
            }

            // Skip uninteresting dead ambient peds unless already tracked
            if (dead && hostPedHandleToNet_.find(p) == hostPedHandleToNet_.end()) continue;

            float minDist = policy::EntityPriorityRanker::MinDistToPlayers(
                px, py, pz, anchors.data(), anchors.size());
            float score = policy::EntityPriorityRanker::ScorePed(
                minDist, combat, shooting, wep != 0, vehNet != 0);
            cands.push_back({ p, score, combat, shooting, vehNet, seat });
        }

        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score < b.score; });

        auto SendPedBatch = [&](size_t begin, uint8_t fullSnapshot) {
            PedBatchPayload batch{};
            batch.timestampMs    = nowMs;
            batch.isFullSnapshot = fullSnapshot;

            uint8_t outCount = 0;
            for (size_t i = begin; i < cands.size() && outCount < MAX_PEDS_PER_BATCH; ++i) {
                const auto& c = cands[i];
                SyncedPedData& dst = batch.peds[outCount++];
                std::memset(&dst, 0, sizeof(dst));
                dst.netId = AllocateHostPedNetId(c.ped);
                iv::GetCharModel(c.ped, &dst.modelHash);
                iv::GetCurrentCharWeapon(c.ped, &dst.weaponHash);
                uint32_t hp = 200;
                iv::GetCharHealth(c.ped, &hp);
                dst.health = static_cast<int16_t>(std::min<uint32_t>(hp, 30000));
                iv::GetCharCoordinates(c.ped, &dst.posX, &dst.posY, &dst.posZ);
                iv::GetCharVelocity(c.ped, &dst.velX, &dst.velY, &dst.velZ);
                iv::GetCharHeading(c.ped, &dst.heading);
                iv::GetOffsetFromCharInWorldCoords(c.ped, 0.0f, 20.0f, 0.4f, &dst.aimX, &dst.aimY, &dst.aimZ);
                dst.vehNetId  = c.vehNet;
                dst.seatIndex = c.seat;

                uint16_t f = NPF_NONE;
                if (iv::IsCharDead(c.ped)) f |= NPF_DEAD;
                if (c.inCombat)            f |= NPF_IN_COMBAT | NPF_HOSTILE;
                if (c.shooting)            f |= NPF_SHOOTING;
                if (c.vehNet != 0)         f |= NPF_IN_VEHICLE;
                dst.flags = f;
            }
            batch.count = outCount;
            net.QueueUnreliable(MsgType::PedBatch, &batch, BatchWireSize(batch));
        };

        // Batch 0: top peds as the authoritative full snapshot.
        SendPedBatch(0, 1);
        // Batch 1: overflow peds (if any) as a non-snapshot follow-up.
        if (cands.size() > MAX_PEDS_PER_BATCH) {
            SendPedBatch(MAX_PEDS_PER_BATCH, 0);
        }
    }

    void TickHostCutsceneMonitor(iv::Ped localPed, NetClient& net) {
        std::string curName = IVHooks::Instance().GetCurrentCutsceneName();
        bool loaded = iv::HasCutsceneLoaded();
        bool finished = iv::HasCutsceneFinished();
        bool activeNow = !curName.empty() && loaded && !finished;

        if (activeNow && !hostCutsceneActive_) {
            hostCutsceneActive_ = true;
            hostCutsceneName_   = curName;
            CutsceneEventPayload ce{};
            ce.active = 1;
            std::strncpy(ce.cutsceneName, curName.c_str(), sizeof(ce.cutsceneName) - 1);
            iv::GetCharCoordinates(localPed, &ce.posX, &ce.posY, &ce.posZ);
            net.SendReliable(MsgType::CutsceneEvent, ce);
            GCIV_LOG("WorldSync: Host cutscene started '%s'", curName.c_str());
        } else if (!activeNow && hostCutsceneActive_) {
            hostCutsceneActive_ = false;
            CutsceneEventPayload ce{};
            ce.active        = 0;
            ce.freeSeatIndex = -2;
            std::strncpy(ce.cutsceneName, hostCutsceneName_.c_str(), sizeof(ce.cutsceneName) - 1);
            iv::GetCharCoordinates(localPed, &ce.posX, &ce.posY, &ce.posZ);

            if (iv::IsCharInAnyCar(localPed)) {
                iv::Vehicle v = 0;
                iv::StoreCarCharIsInNoSave(localPed, &v);
                if (iv::DoesVehicleExist(v)) {
                    ce.hostInVehicle = 1;
                    ce.hostVehNetId  = AllocateHostVehNetId(v);
                    uint32_t maxP = 0;
                    iv::GetMaximumNumberOfPassengers(v, &maxP);
                    for (uint32_t s = 0; s < std::min<uint32_t>(maxP, 8); ++s) {
                        if (iv::IsCarPassengerSeatFree(v, s)) {
                            ce.freeSeatIndex = static_cast<int8_t>(s);
                            break;
                        }
                    }
                }
            }
            net.SendReliable(MsgType::CutsceneEvent, ce);
            GCIV_LOG("WorldSync: Host cutscene ended '%s'", hostCutsceneName_.c_str());
            hostCutsceneName_.clear();
        }
    }

    // --- PARTNER TICK ---
    void TickPartner(uint32_t nowMs, float dt, iv::Ped localPed, NetClient& net, const ClientConfig& cfg) {
#ifdef GCIV_DEBUG
        if (nowMs - dbgLastSummaryMs_ >= 5000) {
            dbgLastSummaryMs_ = nowMs;
            int inVehFlag = 0, noCar = 0, alive = 0;
            for (const auto& kv : partnerPeds_) {
                const auto& pe = kv.second;
                if (iv::DoesCharExist(pe.handle)) ++alive;
                if ((pe.data.flags & NPF_IN_VEHICLE) != 0 && pe.data.vehNetId != 0) {
                    ++inVehFlag;
                    if (!iv::DoesVehicleExist(GetLocalVehicleByNetId(pe.data.vehNetId, false))) ++noCar;
                }
            }
            GCIV_DBG("[GCDBG] partner sync: peds=%zu alive=%d inVehFlag=%d noLocalCar=%d vehicles=%zu bulletsRecv=%u remoteShootTasks=%u",
                     partnerPeds_.size(), alive, inVehFlag, noCar, partnerVehicles_.size(), dbgBulletsRecv_, dbgRemoteShootTasks_);
        }
#endif
        // 1. Clean World: zero ambient density + safe pruning of un-synced ambient entities
        if (cfg.cleanWorld) {
            iv::SetCarDensityMultiplier(0.0f);
            iv::SetRandomCarDensityMultiplier(0.0f);
            iv::SetParkedCarDensityMultiplier(0.0f);
            iv::SetPedDensityMultiplier(0.0f);
            iv::SetScenarioPedDensityMultiplier(0.0f, 0.0f);

            if (nowMs - lastCleanWorldMs_ >= 600) {
                lastCleanWorldMs_ = nowMs;
                PruneUnsyncedAmbientWorld(localPed);
            }
        }

        // 2. Smooth synced vehicle update + Partner-driven vehicle upstream sync
        UpdateSyncedVehiclesKinematics(nowMs, dt, localPed, net.GetLocalPlayerId(), false);
        if (nowMs - lastPartnerVehSendMs_ >= 50) {
            lastPartnerVehSendMs_ = nowMs;
            SendPartnerDrivenVehicle(nowMs, localPed, net);
        }

        // 3. Synced mission/combat peds + Partner combat damage detection
        UpdatePartnerSyncedPeds(nowMs, dt, localPed, net);

        // 4. Detect Partner damage dealt to synced vehicles
        CheckPartnerVehicleDamage(localPed, net);

        // 5. Cutscene completion safety on Partner
        if (partnerInCutscene_ && iv::HasCutsceneFinished()) {
            iv::StopCutscene();
            iv::ClearCutscene();
            partnerInCutscene_ = false;
        }
    }

    void PruneUnsyncedAmbientWorld(iv::Ped localPed) {
        IVHooks::Instance().SetTickPhase("world.PruneSetup");
        std::unordered_set<iv::Vehicle> keepVehs;
        std::unordered_set<iv::Ped>     keepPeds;

        keepPeds.insert(localPed);
        for (const auto& kv : remotePlayers_) {
            if (kv.second.ped != 0) keepPeds.insert(kv.second.ped);
        }
        for (const auto& kv : partnerPeds_) {
            if (kv.second.handle != 0) keepPeds.insert(kv.second.handle);
        }

        if (iv::IsCharInAnyCar(localPed)) {
            iv::Vehicle v = 0;
            iv::StoreCarCharIsInNoSave(localPed, &v);
            if (v != 0) keepVehs.insert(v);
        }
        iv::Vehicle lastCar = 0;
        iv::GetPlayersLastCarNoSave(&lastCar);
        if (lastCar != 0) keepVehs.insert(lastCar);

        for (const auto& kv : partnerVehicles_) {
            if (kv.second.handle != 0) keepVehs.insert(kv.second.handle);
        }

        // Prune ONLY pure ambient population peds (m_nCreatedBy == 1), never touching script/mission peds
        IVHooks::Instance().SetTickPhase("world.PrunePeds");
        iv::GetAllPedHandles(tmpPeds_);
        int removedPeds = 0;
        for (iv::Ped p : tmpPeds_) {
            if (removedPeds >= 8) break;
            if (keepPeds.count(p)) continue;
            if (!IVHooks::Instance().IsPedAmbient(p)) continue;
            if (iv::IsCharInAnyCar(p)) {
                iv::Vehicle v = 0;
                iv::StoreCarCharIsInNoSave(p, &v);
                if (keepVehs.count(v) || iv::IsCarAMissionCar(v)) continue;
                iv::WarpCharFromCarToCoord(p, 0.0f, 0.0f, -50.0f);
            }
            iv::Ped copy = p;
            iv::DeleteChar(&copy);
            ++removedPeds;
        }

        // Prune un-synced unoccupied ambient cars (protecting mission cars, synced cars, and occupied cars)
        IVHooks::Instance().SetTickPhase("world.PruneVehs");
        iv::GetAllVehicleHandles(tmpVehs_);
        int removedVehs = 0;
        for (iv::Vehicle v : tmpVehs_) {
            if (removedVehs >= 6) break;
            if (keepVehs.count(v)) continue;
            if (iv::IsCarAMissionCar(v)) continue;
            iv::Ped drv = 0;
            iv::GetDriverOfCar(v, &drv);
            uint32_t numPass = 0;
            iv::GetNumberOfPassengers(v, &numPass);
            if (iv::DoesCharExist(drv) || numPass > 0) continue;
            iv::Vehicle copy = v;
            iv::DeleteCar(&copy);
            ++removedVehs;
        }
        IVHooks::Instance().SetTickPhase("world.Tick");
    }

    void UpdateSyncedVehiclesKinematics(uint32_t nowMs, float dt, iv::Ped localPed, uint32_t localId, bool isHost) {
        iv::Vehicle localVeh = 0;
        if (iv::IsCharInAnyCar(localPed)) {
            iv::StoreCarCharIsInNoSave(localPed, &localVeh);
        }

        for (auto it = partnerVehicles_.begin(); it != partnerVehicles_.end();) {
            SyncedVehicleEntry& e = it->second;

            // Garbage-collect stale synced vehicles (never delete the car the local player is in)
            if (nowMs - e.lastRecvMs > 3500 && e.handle != localVeh) {
                GCIV_DBG("[GCDBG] veh net=%u dropped: no update for %ums", e.netId, static_cast<unsigned>(nowMs - e.lastRecvMs));
                if (!isHost && iv::DoesVehicleExist(e.handle)) {
                    iv::Vehicle copy = e.handle;
                    iv::DeleteCar(&copy);
                }
                it = partnerVehicles_.erase(it);
                continue;
            }

            // Spawn vehicle non-blockingly if missing
            if (!iv::DoesVehicleExist(e.handle)) {
                uint32_t model = e.data.modelHash;
                if (model == 0 || !iv::IsModelInCdimage(model) || !iv::IsThisModelAVehicle(model)) {
                    model = iv::Models::DefaultFallbackCar();
                }
                if (e.streamingModel != model) {
                    e.streamingModel = model;
                    e.streamStartMs  = nowMs;
                    iv::RequestModel(model);
                }
                if (!iv::HasModelLoaded(model)) {
                    ++it;
                    continue;
                }
                iv::Vehicle v = 0;
                iv::CreateCar(model, e.data.posX, e.data.posY, e.data.posZ, &v, true);
                iv::MarkModelAsNoLongerNeeded(model);
                e.streamingModel = 0;
                if (!iv::DoesVehicleExist(v)) {
                    ++it;
                    continue;
                }
                iv::SetCarAsMissionCar(v);
                iv::SetCarProofs(v, false, true, false, true, false);
                iv::SetVehicleQuaternion(v, e.data.qx, e.data.qy, e.data.qz, e.data.qw);
                iv::ChangeCarColour(v, e.data.color1, e.data.color2);
                iv::SetExtraCarColours(v, e.data.color3, e.data.color4);
                e.handle = v;
                e.lastC1 = e.data.color1; e.lastC2 = e.data.color2;
                e.lastC3 = e.data.color3; e.lastC4 = e.data.color4;
                e.lastOnFire = false;
                uint32_t hp = 1000;
                iv::GetCarHealth(v, &hp);
                e.lastKnownHealth = hp;
                if (isHost) {
                    hostVehHandleToNet_[v]     = e.netId;
                    hostVehNetToHandle_[e.netId] = v;
                }
            }

            // Check if local player is driving this synced vehicle -> DO NOT overwrite local driver's physics!
            iv::Ped drv = 0;
            iv::GetDriverOfCar(e.handle, &drv);
            bool localIsDriver = (drv == localPed);
            if (localIsDriver || (!isHost && e.data.ownerPlayerId == localId && e.handle == localVeh)) {
                ++it;
                continue;
            }

            // Render-delayed interpolated pose from the snapshot ring
            // (linear position + quaternion slerp + bounded extrapolation)
            ext::VehiclePose target{};
            ext::VehiclePose pa{}, pb{};
            float alpha = 0.0f, extrapSec = 0.0f;
            if (e.poses.Sample(nowMs, pa, pb, alpha, extrapSec)) {
                ext::BlendVehiclePose(pa, pb, alpha, extrapSec, target);
            } else {
                target.posX = e.data.posX;
                target.posY = e.data.posY;
                target.posZ = e.data.posZ;
                target.velX = e.data.velX;
                target.velY = e.data.velY;
                target.velZ = e.data.velZ;
                target.qx = e.data.qx;
                target.qy = e.data.qy;
                target.qz = e.data.qz;
                target.qw = e.data.qw;
            }

            float speed = std::sqrt(target.velX * target.velX + target.velY * target.velY + target.velZ * target.velZ);
            float horizSpeed = std::sqrt(target.velX * target.velX + target.velY * target.velY);

            float cx = 0, cy = 0, cz = 0;
            iv::GetCarCoordinates(e.handle, &cx, &cy, &cz);
            float dist = Math::Dist3D(cx, cy, cz, target.posX, target.posY, target.posZ);

            float cqx = 0, cqy = 0, cqz = 0, cqw = 1.0f;
            iv::GetVehicleQuaternion(e.handle, &cqx, &cqy, &cqz, &cqw);
            float tqx = target.qx, tqy = target.qy, tqz = target.qz, tqw = target.qw;
            Math::QuatNormalize(tqx, tqy, tqz, tqw);

            if (policy::ShouldTeleportSnap(cx - target.posX, cy - target.posY,
                                           cz - target.posZ, e.poses.teleportSnapDist)) {
                iv::SetCarCoordinatesNoOffset(e.handle, target.posX, target.posY, target.posZ);
                iv::SetVehicleQuaternion(e.handle, tqx, tqy, tqz, tqw);
                iv::SetCarForwardSpeed(e.handle, (speed >= 0.35f) ? Math::Clamp(horizSpeed, 0.0f, 55.0f) : 0.0f);
            } else if (speed < 0.35f) {
                // Stopped vehicle: gentle exponential settle + zero velocity impulse
                float a = 1.0f - std::exp(-10.0f * dt);
                if (dist > 0.03f) {
                    iv::SetCarCoordinatesNoOffset(e.handle,
                                                  Math::Lerp(cx, target.posX, a),
                                                  Math::Lerp(cy, target.posY, a),
                                                  Math::Lerp(cz, target.posZ, a));
                }
                float nqx, nqy, nqz, nqw;
                Math::QuatSlerp(cqx, cqy, cqz, cqw, tqx, tqy, tqz, tqw, a, nqx, nqy, nqz, nqw);
                iv::SetVehicleQuaternion(e.handle, nqx, nqy, nqz, nqw);
                float curSpd = 0.0f;
                iv::GetCarSpeed(e.handle, &curSpd);
                if (curSpd > 0.25f) {
                    iv::SetCarForwardSpeed(e.handle, 0.0f);
                }
            } else if (physicsVehSync_) {
                // Physics-driven: no per-frame teleport, so the engine's wheel/tyre sim
                // actually runs and the wheels spin. Heading is still slerped to the
                // target and forward speed set, so the copy follows the owner's path.
                // Large drift is still hard-corrected by the dist>14 branch above.
                float aRot = 1.0f - std::exp(-14.0f * dt);
                float nqx, nqy, nqz, nqw;
                Math::QuatSlerp(cqx, cqy, cqz, cqw, tqx, tqy, tqz, tqw, aRot, nqx, nqy, nqz, nqw);
                iv::SetVehicleQuaternion(e.handle, nqx, nqy, nqz, nqw);
                iv::SetCarForwardSpeed(e.handle, Math::Clamp(horizSpeed, 0.0f, 55.0f));
            } else {
                // Moving vehicle: smooth position lerp + Z-clamp + quaternion slerp + wheel-aligned forward speed
                float aPos = 1.0f - std::exp(-16.0f * dt);
                float aRot = 1.0f - std::exp(-14.0f * dt);
                float nx = Math::Lerp(cx, target.posX, aPos);
                float ny = Math::Lerp(cy, target.posY, aPos);
                float nz = (std::fabs(target.posZ - cz) < 1.5f) ? Math::Lerp(cz, target.posZ, aPos) : target.posZ;
                iv::SetCarCoordinatesNoOffset(e.handle, nx, ny, nz);

                float nqx, nqy, nqz, nqw;
                Math::QuatSlerp(cqx, cqy, cqz, cqw, tqx, tqy, tqz, tqw, aRot, nqx, nqy, nqz, nqw);
                iv::SetVehicleQuaternion(e.handle, nqx, nqy, nqz, nqw);
                iv::SetCarForwardSpeed(e.handle, Math::Clamp(horizSpeed, 0.0f, 55.0f));
            }

            // Steady lights, engine, siren, fire, colors (only update on change / gentle refresh so zero flicker)
            bool lightsOn = (e.data.flags & VF_LIGHTS_ON) != 0;
            bool engineOn = (e.data.flags & VF_ENGINE_ON) != 0;
            bool sirenOn  = (e.data.flags & VF_SIREN_ON)  != 0;
            bool onFire   = (e.data.flags & VF_ON_FIRE)   != 0;

            if (lightsOn != e.lastLightsOn || (nowMs - e.lastLightRefreshMs >= 1000)) {
                e.lastLightsOn       = lightsOn;
                e.lastLightRefreshMs = nowMs;
                iv::ForceCarLights(e.handle, lightsOn ? 2 : 1);
            }
            if (engineOn != e.lastEngineOn) {
                e.lastEngineOn = engineOn;
                iv::SetCarEngineOn(e.handle, engineOn, true);
            }
            if (sirenOn != e.lastSirenOn) {
                e.lastSirenOn = sirenOn;
                iv::SwitchCarSiren(e.handle, sirenOn);
            }
            if (onFire != e.lastOnFire) {
                e.lastOnFire = onFire;
                if (onFire) iv::StartCarFire(e.handle);
                else        iv::ExtinguishCarFire(e.handle);
            }
            if (e.data.color1 != e.lastC1 || e.data.color2 != e.lastC2) {
                iv::ChangeCarColour(e.handle, e.data.color1, e.data.color2);
                e.lastC1 = e.data.color1;
                e.lastC2 = e.data.color2;
            }
            if (e.data.color3 != e.lastC3 || e.data.color4 != e.lastC4) {
                iv::SetExtraCarColours(e.handle, e.data.color3, e.data.color4);
                e.lastC3 = e.data.color3;
                e.lastC4 = e.data.color4;
            }
            // the owner's car is the real one: mirror its health, and rebuild a copy that blew up on its own
            if ((e.data.flags & VF_DEAD) != 0) {
                if (!iv::IsCarDead(e.handle)) {
                    iv::ExplodeCar(e.handle, true, false);
                    // this blast mirrors one we already got or will get: mark it so
                    // TickExplosionSync does not rebroadcast it back to the owner
                    if (explosionEchoFn_) {
                        float ex = 0, ey = 0, ez = 0;
                        iv::GetCarCoordinates(e.handle, &ex, &ey, &ez);
                        explosionEchoFn_(ex, ey, ez, nowMs);
                    }
                }
            } else if (iv::IsCarDead(e.handle)) {
                GCIV_DBG("[GCDBG] veh net=%u copy died locally but the owner's car is alive, rebuilding", e.netId);
                iv::Vehicle dead = e.handle;
                iv::DeleteCar(&dead);
                e.handle = 0;
            } else if (e.data.healthPct != 0 && nowMs - e.lastHpApplyMs >= 250) {
                e.lastHpApplyMs = nowMs;
                const uint32_t want = (static_cast<uint32_t>(e.data.healthPct) * 1000u + 127u) / 255u;
                uint32_t have = 1000;
                iv::GetCarHealth(e.handle, &have);
                if (have + 40 < want || have > want + 40) {
                    iv::SetCarHealth(e.handle, want);
                    e.lastKnownHealth = want;
                }
                if (e.data.engineHealth > 0.0f) iv::SetEngineHealth(e.handle, e.data.engineHealth);
            }

            ++it;
        }
    }

    void SendPartnerDrivenVehicle(uint32_t nowMs, iv::Ped localPed, NetClient& net) {
        if (!iv::IsCharInAnyCar(localPed)) return;
        iv::Vehicle v = 0;
        iv::StoreCarCharIsInNoSave(localPed, &v);
        if (!iv::DoesVehicleExist(v)) return;

        iv::Ped drv = 0;
        iv::GetDriverOfCar(v, &drv);
        if (drv != localPed) return;

        uint32_t netId = GetNetIdForLocalVehicle(v, false);
        if (netId == 0) {
            // Assign Partner-local netId range (0x80000000 | playerId<<16 | counter) so Host can spawn it
            auto it = partnerDrivenNets_.find(v);
            if (it == partnerDrivenNets_.end()) {
                netId = 0x80000000u | ((net.GetLocalPlayerId() & 0xFFu) << 16) | (nextPartnerVehSeq_++ & 0xFFFFu);
                partnerDrivenNets_[v] = netId;
            } else {
                netId = it->second;
            }
        }

        uint32_t curH = 12, curM = 0;
        iv::GetTimeOfDay(&curH, &curM);
        bool isNight = (curH >= 20 || curH < 6);

        VehicleBatchPayload batch{};
        batch.timestampMs    = nowMs;
        batch.count          = 1;
        batch.isFullSnapshot = 0;
        PackVehicleData(v, netId, net.GetLocalPlayerId(), false, true, isNight, batch.vehicles[0]);
        net.QueueUnreliable(MsgType::VehicleBatch, &batch, BatchWireSize(batch));
    }

    void UpdatePartnerSyncedPeds(uint32_t nowMs, float dt, iv::Ped localPed, NetClient& net) {
        for (auto it = partnerPeds_.begin(); it != partnerPeds_.end();) {
            SyncedPedEntry& e = it->second;

            if (nowMs - e.lastRecvMs > 3000) {
                if (iv::DoesCharExist(e.handle)) {
                    iv::Ped copy = e.handle;
                    iv::DeleteChar(&copy);
                }
                it = partnerPeds_.erase(it);
                continue;
            }

            // Spawn synced ped non-blockingly (never spawn "player" model as an NPC ped)
            if (!iv::DoesCharExist(e.handle)) {
                uint32_t model = e.data.modelHash;
                if (model == 0 || model == iv::Models::PLAYER_NIKO || model == iv::Joaat("player") ||
                    !iv::IsModelInCdimage(model) || !iv::IsThisModelAPed(model)) {
                    model = iv::Models::MultiplayerMale();
                }
                if (e.streamingModel != model) {
                    e.streamingModel = model;
                    e.streamStartMs  = nowMs;
                    iv::RequestModel(model);
                }
                if (!iv::HasModelLoaded(model)) {
                    ++it;
                    continue;
                }
                iv::Ped p = 0;
                iv::CreateChar(4, model, e.data.posX, e.data.posY, e.data.posZ, &p, true);
                iv::MarkModelAsNoLongerNeeded(model);
                e.streamingModel = 0;
                if (!iv::DoesCharExist(p)) {
                    ++it;
                    continue;
                }
                iv::SetCharDefaultComponentVariation(p);
                iv::SetCharAsMissionChar(p);
                iv::SetBlockingOfNonTemporaryEvents(p, true);
                iv::SetCharDropsWeaponsWhenDead(p, false);
                e.handle = p;
                e.lastKnownHealth = (e.data.health > 0) ? static_cast<uint32_t>(e.data.health) : 200u;
                iv::SetCharHealth(p, e.lastKnownHealth);
            }

            const bool localDead = iv::IsCharDead(e.handle);
            // Detect Partner damage dealt to this synced ped -> relay to Host!
            // Run even if the lethal shot killed the ped on this exact frame so
            // one-shot headshots still relay EntityDamage and arm lethal-blow grace.
            if ((e.data.flags & NPF_DEAD) == 0 &&
                !policy::CollisionAndDamageGuard::IsWithinLethalBlowGrace(e.lethalHitMs, nowMs)) {
                uint32_t curHp = 0;
                iv::GetCharHealth(e.handle, &curHp);
                bool hitByLocal = iv::HasCharBeenDamagedByChar(e.handle, localPed, false);
                if (hitByLocal) {
                    iv::ClearCharLastDamageEntity(e.handle);
                    int delta = static_cast<int>(e.lastKnownHealth) - static_cast<int>(curHp);
                    bool deadNow = (curHp == 0 || iv::IsCharDead(e.handle));
                    if (deadNow && delta < 200) delta = 200;
                    else if (delta < 18) delta = 25;
                    EntityDamagePayload dmg{};
                    dmg.attackerPlayerId = net.GetLocalPlayerId();
                    dmg.targetNetId      = e.netId;
                    iv::GetCurrentCharWeapon(localPed, &dmg.weaponHash);
                    dmg.damage           = static_cast<int16_t>(std::min(delta, 500));
                    dmg.isVehicle        = 0;
                    dmg.isHeadshot       = (deadNow || curHp <= 100 || delta >= 100) ? 1 : 0;
                    net.SendReliable(MsgType::EntityDamage, dmg);
                    if (deadNow) {
                        e.lethalHitMs = (nowMs != 0) ? nowMs : 1u;
                    }
                }
                e.lastKnownHealth = localDead ? 0u : curHp;
            }

            // dead here but the host still has it alive: leave the corpse where it fell instead of dragging it along
            if (localDead && (e.data.flags & NPF_DEAD) == 0) {
                ++it;
                continue;
            }

            // Lethal-blow grace: never snap/stand a freshly killed ped upright
            // before the Host relays the authoritative NPF_DEAD state.
            if (iv::IsCharDead(e.handle) &&
                policy::CollisionAndDamageGuard::IsWithinLethalBlowGrace(e.lethalHitMs, nowMs)) {
                e.lastKnownHealth = 0;
                ++it;
                continue;
            }

            // Apply authoritative dead / health state
            if ((e.data.flags & NPF_DEAD) != 0) {
                if (!iv::IsCharDead(e.handle)) {
                    iv::SetCharHealth(e.handle, 0);
                }
                ++it;
                continue;
            }

            // Weapon sync
            if (e.data.weaponHash != e.lastWeapon) {
                if (e.data.weaponHash != 0) {
                    if (!iv::HasCharGotWeapon(e.handle, e.data.weaponHash)) {
                        iv::GiveWeaponToChar(e.handle, e.data.weaponHash, 250, false);
                    }
                    iv::SetCurrentCharWeapon(e.handle, e.data.weaponHash, true);
                }
                e.lastWeapon = e.data.weaponHash;
            }

            // Vehicle seat or on-foot interpolation
            bool inVeh = false;
            bool dbgWantsVeh = (e.data.flags & NPF_IN_VEHICLE) != 0 && e.data.vehNetId != 0;
            if (dbgWantsVeh) {
                iv::Vehicle v = GetLocalVehicleByNetId(e.data.vehNetId, false);
                if (iv::DoesVehicleExist(v)) {
                    inVeh = true;
                    if (SeatPedInVehicle(e.handle, v, e.data.seatIndex)) {
                        if (e.hidden) {
                            iv::SetCharVisible(e.handle, true);
                            iv::SetCharCollision(e.handle, true);
                            e.hidden = false;
                        }
                    } else {
                        // car is full here: keep the ped out of sight instead of standing on the roof
                        if (!e.hidden) {
                            iv::SetCharVisible(e.handle, false);
                            iv::SetCharCollision(e.handle, false);
                            e.hidden = true;
                        }
                        if (nowMs - e.dbgLastLogMs >= 2000) {
                            e.dbgLastLogMs = nowMs;
                            GCIV_DBG("[GCDBG] ped net=%u no free seat in veh net=%u (seat=%d), hidden",
                                     e.netId, e.data.vehNetId, static_cast<int>(e.data.seatIndex));
                        }
                    }
                } else if (nowMs - e.dbgLastLogMs >= 2000) {
                    e.dbgLastLogMs = nowMs;
                    GCIV_DBG("[GCDBG] ped net=%u flagged in-vehicle but veh net=%u has no local car yet (seat=%d), placing on foot",
                             e.netId, e.data.vehNetId, static_cast<int>(e.data.seatIndex));
                }
            }

            if (!inVeh) {
                if (e.hidden) {
                    iv::SetCharVisible(e.handle, true);
                    iv::SetCharCollision(e.handle, true);
                    e.hidden = false;
                }
                if (iv::IsCharInAnyCar(e.handle)) {
                    iv::WarpCharFromCarToCoord(e.handle, e.data.posX, e.data.posY, e.data.posZ);
                }

                // Render-delayed interpolated pose from the snapshot ring
                ext::PedPose target{};
                ext::PedPose pa{}, pb{};
                float alpha = 0.0f, extrapSec = 0.0f;
                if (e.poses.Sample(nowMs, pa, pb, alpha, extrapSec)) {
                    ext::BlendPedPose(pa, pb, alpha, extrapSec, target);
                } else {
                    target.posX    = e.data.posX;
                    target.posY    = e.data.posY;
                    target.posZ    = e.data.posZ;
                    target.heading = e.data.heading;
                }

                float cx = 0, cy = 0, cz = 0, ch = 0;
                iv::GetCharCoordinates(e.handle, &cx, &cy, &cz);
                iv::GetCharHeading(e.handle, &ch);
                float d = Math::Dist3D(cx, cy, cz, target.posX, target.posY, target.posZ);
                if (policy::ShouldTeleportSnap(cx - target.posX, cy - target.posY,
                                               cz - target.posZ, e.poses.teleportSnapDist)) {
                    iv::SetCharCoordinatesNoOffset(e.handle, target.posX, target.posY, target.posZ);
                    iv::SetCharHeading(e.handle, target.heading);
                } else if (d > 0.04f) {
                    float a = 1.0f - std::exp(-12.0f * dt);
                    iv::SetCharCoordinatesNoOffset(e.handle,
                                                   Math::Lerp(cx, target.posX, a),
                                                   Math::Lerp(cy, target.posY, a),
                                                   Math::Lerp(cz, target.posZ, a));
                    iv::SetCharHeading(e.handle, Math::LerpAngleDeg(ch, target.heading, a));
                }

                const float hs = std::sqrt(e.data.velX * e.data.velX + e.data.velY * e.data.velY);
                if ((e.data.flags & NPF_SHOOTING) != 0) {
                    if (nowMs - e.lastTaskMs >= 300) {
                        e.lastTaskMs = nowMs;
                        iv::TaskShootAtCoord(e.handle, e.data.aimX, e.data.aimY, e.data.aimZ, 350, 3);
                    }
                } else if (hs > 0.6f && nowMs - e.lastTaskMs >= 400) {
                    // without a locomotion task the ped is just dragged along and slides
                    e.lastTaskMs = nowMs;
                    const uint32_t mode = (hs > 4.2f) ? 4u : ((hs > 1.8f) ? 3u : 2u);
                    iv::TaskGoStraightToCoord(e.handle, target.posX + e.data.velX * 0.5f, target.posY + e.data.velY * 0.5f, target.posZ, mode, 600);
                }
            }

            ++it;
        }
    }

    // seats a synced ped in its own seat, else any free one; false when the car is full
    bool SeatPedInVehicle(iv::Ped ped, iv::Vehicle v, int seat) {
        if (iv::IsCharInCar(ped, v)) return true;
        iv::Ped drv = 0;
        iv::GetDriverOfCar(v, &drv);
        const bool driverFree = !iv::DoesCharExist(drv);
        if (seat < 0 && driverFree) {
            iv::WarpCharIntoCar(ped, v);
            if (iv::IsCharInCar(ped, v)) return true;
        }
        uint32_t maxP = 0;
        iv::GetMaximumNumberOfPassengers(v, &maxP);
        if (seat >= 0 && iv::IsCarPassengerSeatFree(v, static_cast<uint32_t>(seat))) {
            iv::WarpCharIntoCarAsPassenger(ped, v, static_cast<uint32_t>(seat));
            if (iv::IsCharInCar(ped, v)) return true;
        }
        for (uint32_t s = 0; s < std::min<uint32_t>(maxP, 8); ++s) {
            if (!iv::IsCarPassengerSeatFree(v, s)) continue;
            iv::WarpCharIntoCarAsPassenger(ped, v, s);
            if (iv::IsCharInCar(ped, v)) return true;
        }
        if (driverFree) {
            iv::WarpCharIntoCar(ped, v);
            if (iv::IsCharInCar(ped, v)) return true;
        }
        return false;
    }

    void CheckPartnerVehicleDamage(iv::Ped localPed, NetClient& net) {
        // ramming from inside a car is not reported: the host already sees our car as a synced vehicle and
        // takes its own collision damage, so a report on top (with the 40 point minimum) stacked until the car blew up
        const bool inCar = iv::IsCharInAnyCar(localPed);
        for (auto& kv : partnerVehicles_) {
            SyncedVehicleEntry& e = kv.second;
            if (!iv::DoesVehicleExist(e.handle)) continue;
            if (iv::HasCarBeenDamagedByChar(e.handle, localPed)) {
                iv::ClearCarLastDamageEntity(e.handle);
                uint32_t curHp = 1000;
                iv::GetCarHealth(e.handle, &curHp);
                int delta = static_cast<int>(e.lastKnownHealth) - static_cast<int>(curHp);
                GCIV_DBG("[GCDBG] partner car net=%u damaged by local ped: inCar=%d hp=%u lastKnown=%u delta=%d%s",
                         e.netId, inCar ? 1 : 0, curHp, e.lastKnownHealth, delta, inCar ? " (not reported)" : "");
                e.lastKnownHealth = curHp;
                if (inCar) continue;
                if (delta < 25) delta = 40;

                EntityDamagePayload dmg{};
                dmg.attackerPlayerId = net.GetLocalPlayerId();
                dmg.targetNetId      = e.netId;
                iv::GetCurrentCharWeapon(localPed, &dmg.weaponHash);
                dmg.damage           = static_cast<int16_t>(std::min(delta, 1000));
                dmg.isVehicle        = 1;
                dmg.isHeadshot       = 0;
                net.SendReliable(MsgType::EntityDamage, dmg);
            }
        }
    }

    void SyncPartnerMissionBlips(const WorldStatePayload& ws) {
        CleanupSyncedBlips();
        uint8_t cnt = std::min<uint8_t>(ws.blipCount, MAX_SYNCED_BLIPS);
        for (uint8_t i = 0; i < cnt; ++i) {
            const auto& bd = ws.blips[i];
            iv::Blip b = 0;
            iv::AddBlipForCoord(bd.x, bd.y, bd.z, &b);
            if (iv::DoesBlipExist(b)) {
                iv::ChangeBlipColour(b, bd.color);
                if (bd.sprite != 0) iv::ChangeBlipSprite(b, bd.sprite);
                iv::SetBlipAsShortRange(b, false);
                syncedBlips_.push_back(b);
            }
        }
    }

    void TickFadeRegroup(uint32_t nowMs, iv::Ped localPed) {
        if (!fadeRegroup_.active) return;

        // Hard 2.5s safety timeout: NEVER leave the player stuck faded out!
        if (nowMs - fadeRegroup_.startMs >= 2500) {
            iv::DoScreenFadeIn(250);
            iv::SetPlayerControl(iv::GetPlayerId(), true);
            fadeRegroup_.active = false;
            return;
        }

        if (fadeRegroup_.stage == 0) {
            if (iv::IsScreenFadedOut() || (nowMs - fadeRegroup_.startMs >= 400)) {
                iv::RequestCollisionAtPosn(fadeRegroup_.x, fadeRegroup_.y, fadeRegroup_.z);
                bool seated = false;
                if (fadeRegroup_.vehNetId != 0 && fadeRegroup_.seatIndex >= 0) {
                    iv::Vehicle v = GetLocalVehicleByNetId(fadeRegroup_.vehNetId, false);
                    if (iv::DoesVehicleExist(v) && iv::IsCarPassengerSeatFree(v, static_cast<uint32_t>(fadeRegroup_.seatIndex))) {
                        iv::LockCarDoors(v, 1);
                        iv::WarpCharIntoCarAsPassenger(localPed, v, static_cast<uint32_t>(fadeRegroup_.seatIndex));
                        seated = iv::IsCharInCar(localPed, v);
                    }
                }
                if (!seated) {
                    if (iv::IsCharInAnyCar(localPed)) {
                        iv::WarpCharFromCarToCoord(localPed, fadeRegroup_.x + 1.8f, fadeRegroup_.y + 1.8f, fadeRegroup_.z + 0.3f);
                    } else {
                        iv::SetCharCoordinates(localPed, fadeRegroup_.x + 1.8f, fadeRegroup_.y + 1.8f, fadeRegroup_.z + 0.3f);
                    }
                }
                iv::DoScreenFadeIn(350);
                fadeRegroup_.stage = 1;
                fadeRegroup_.fadeInStartMs = nowMs;
            }
        } else if (fadeRegroup_.stage == 1) {
            if (iv::IsScreenFadedIn() || (nowMs - fadeRegroup_.fadeInStartMs >= 600)) {
                iv::SetPlayerControl(iv::GetPlayerId(), true);
                fadeRegroup_.active = false;
            }
        }
    }

    void DestroyRemotePlayerVisuals(RemotePlayer& rp) {
        if (iv::DoesBlipExist(rp.blip)) {
            iv::RemoveBlip(rp.blip);
            rp.blip = 0;
        }
        if (iv::DoesCharExist(rp.ped)) {
            iv::Ped copy = rp.ped;
            iv::DeleteChar(&copy);
            rp.ped = 0;
        }
        rp.spawnedModel = 0;
    }

    void CleanupRemotePlayers() {
        for (auto& kv : remotePlayers_) {
            DestroyRemotePlayerVisuals(kv.second);
        }
        remotePlayers_.clear();
    }

    void CleanupPartnerEntities() {
        for (auto& kv : partnerVehicles_) {
            if (iv::DoesVehicleExist(kv.second.handle)) {
                iv::Vehicle copy = kv.second.handle;
                iv::DeleteCar(&copy);
            }
        }
        partnerVehicles_.clear();
        for (auto& kv : partnerPeds_) {
            if (iv::DoesCharExist(kv.second.handle)) {
                iv::Ped copy = kv.second.handle;
                iv::DeleteChar(&copy);
            }
        }
        partnerPeds_.clear();
    }

    void CleanupSyncedBlips() {
        for (iv::Blip b : syncedBlips_) {
            if (iv::DoesBlipExist(b)) iv::RemoveBlip(b);
        }
        syncedBlips_.clear();
    }

    struct FadeRegroupState {
        bool     active        = false;
        int      stage         = 0;
        uint32_t startMs       = 0;
        uint32_t fadeInStartMs = 0;
        float    x = 0, y = 0, z = 0;
        uint32_t vehNetId      = 0;
        int8_t   seatIndex     = -2;
    };

    ToastFn toastFn_;
    ExplosionEchoFn explosionEchoFn_;

    std::unordered_map<uint32_t, RemotePlayer>       remotePlayers_;
    std::unordered_map<uint32_t, SyncedVehicleEntry> partnerVehicles_;
    std::unordered_map<uint32_t, SyncedPedEntry>     partnerPeds_;
    std::vector<iv::Blip>                            syncedBlips_;

    // Host authoritative entity maps
    uint32_t nextNetId_         = 100;
    uint32_t nextPartnerVehSeq_ = 1;
    std::unordered_map<iv::Vehicle, uint32_t> hostVehHandleToNet_;
    std::unordered_map<uint32_t, iv::Vehicle> hostVehNetToHandle_;
    std::unordered_map<uint32_t, uint32_t>    hostVehOwners_;
    std::unordered_set<uint32_t>              hostWingmanNets_;
    std::unordered_map<iv::Ped, uint32_t>     hostPedHandleToNet_;
    std::unordered_map<uint32_t, iv::Ped>     hostPedNetToHandle_;
    std::unordered_map<iv::Vehicle, uint32_t> partnerDrivenNets_;

    std::vector<iv::Vehicle> tmpVehs_;
    std::vector<iv::Ped>     tmpPeds_;

    WorldStatePayload lastWorldState_{};
    bool              hasWorldState_ = false;

    // Physics-driven vehicle movement (config PhysicsVehicleSync). When on, moving
    // copies are driven by heading + forward speed instead of a per-frame teleport,
    // so the engine's wheel/tyre physics actually runs. Set from Tick.
    bool              physicsVehSync_ = false;

    bool              hostCutsceneActive_ = false;
    std::string       hostCutsceneName_;
    bool              partnerInCutscene_  = false;
    bool              cutsceneUiHidden_   = false;
    uint32_t          cutsceneUiCheckMs_  = 0;
    uint32_t          dbgLastSummaryMs_   = 0;
    uint32_t          dbgBulletsRecv_     = 0;
    uint32_t          dbgRemoteShootTasks_ = 0;
    FadeRegroupState  fadeRegroup_{};

    ext::RadioSyncHelper     radioHelper_;
    policy::WantedSyncGuard  wantedGuard_;

    uint32_t lastPlayerSendMs_     = 0;

    PlayerStatePayload lastPs_{};

    bool     havePs_ = false;

    uint32_t lastPsSentMs_ = 0;
    uint32_t lastIdsSentMs_ = 0;
    uint32_t lastShotSentMs_       = 0;
    uint32_t lastWorldSendMs_      = 0;
    uint32_t lastVehSendMs_        = 0;
    uint32_t lastPedSendMs_        = 0;
    uint32_t          vehSendTick_ = 0;
    uint32_t          pedSendTick_ = 0;
    uint32_t lastCleanWorldMs_     = 0;
    uint32_t lastPartnerVehSendMs_ = 0;
};

} // namespace gciv
