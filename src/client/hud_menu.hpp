#pragma once

#include "char_studio.hpp"
#include "config.hpp"
#include "iv_natives.hpp"
#include "net_client.hpp"
#include "partner_ride.hpp"
#include "ui_style.hpp"
#include "world_sync.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace gciv {

enum class ActiveMenu : uint8_t {
    None       = 0,
    Connect    = 1, // F9
    CoopMain   = 2, // F7
    CharStudio = 3, // F6 (Partners Only)
};

class HudMenu {
public:
    using OpenConnectMenuFn = std::function<void()>;

    void SetOpenConnectMenuCallback(OpenConnectMenuFn fn) { openConnectMenuFn_ = std::move(fn); }
    bool IsMenuOpen() const { return activeMenu_ != ActiveMenu::None; }

    void SetUiHiddenOut(volatile uint8_t* p) { uiHiddenOut_ = p; }

    // when set, toasts go to the loader's stack so there is only one on screen
    void SetToastForward(std::function<void(const std::string&)> fn) { toastForward_ = std::move(fn); }

    void PushToast(const std::string& text) {
        if (toastForward_) { toastForward_(text); return; }
        uint32_t now = GetTickCount();
        // Avoid identical duplicate spam within 1.5s
        if (!toasts_.empty() && toasts_.back().text == text &&
            now >= toasts_.back().createdMs && (now - toasts_.back().createdMs < 1500)) {
            return;
        }
        toasts_.push_back({ text, now, 4200 });
        while (toasts_.size() > 4) toasts_.pop_front();
        GCIV_LOG("[Toast] %s", text.c_str());
    }

    void CloseMenu() {
        if (activeMenu_ != ActiveMenu::None) {
            activeMenu_   = ActiveMenu::None;
            editingField_ = -1;
            ReleaseControlsIfNeeded();
        }
    }

    void Shutdown() {
        CloseMenu();
    }

    void Tick(uint32_t nowMs, ClientConfig& cfg, NetClient& net,
              WorldSync& world, PartnerRide& ride, CharStudio& studio) {
        bool focused = IsGameWindowFocused();

        // 1. Global hotkeys (only when game window is focused and not typing in a text field)
        if (focused && editingField_ < 0) {
            if (WasKeyJustPressed(VK_F9)) {
#ifdef GCIV_PAYLOAD_DLL
                // Loader owns the F9 Connect / Auto-Updater UI; close any payload menu cleanly
                CloseMenu();
#else
                ToggleMenu(ActiveMenu::Connect);
#endif
            } else if (WasKeyJustPressed(VK_F7)) {
                ToggleMenu(ActiveMenu::CoopMain);
            } else if (WasKeyJustPressed(VK_F6)) {
                if (activeMenu_ == ActiveMenu::CharStudio) {
                    CloseMenu();
                } else if (studio.CanOpenStudio(net.IsConnected(), net.IsHost())) {
                    OpenMenu(ActiveMenu::CharStudio);
                }
            } else if (WasKeyJustPressed(VK_F8)) {
                ride.TriggerRideAlong(net, world, nowMs);
            } else if (WasKeyJustPressed(VK_F10)) {
                ride.TeleportToHost(net, world, nowMs);
            } else if (WasKeyJustPressed(VK_F12)) {
                ride.UnfreezePlayer();
            }
#ifdef GCIV_DEBUG
            if (WasKeyJustPressed(VK_DELETE)) fontPreview_ = !fontPreview_;
#endif
        }
#ifdef GCIV_DEBUG
        if (fontPreview_) ui::FontPreview();
#endif

        // If Partner became Host while CharStudio was open, close it cleanly
        if (activeMenu_ == ActiveMenu::CharStudio && net.IsConnected() && net.IsHost()) {
            CloseMenu();
        }

        // 2. Manage game control lock cleanly while a menu is open
        if (activeMenu_ != ActiveMenu::None) {
            LockControls();
        } else {
            ReleaseControlsIfNeeded();
        }

        // 3. Draw Partner Top HUD Pill
        bool cutsceneHidden = world.CutsceneUiHidden(nowMs);
        if (uiHiddenOut_) *uiHiddenOut_ = cutsceneHidden ? 1 : 0;
        if (cfg.partnerHud && net.IsConnected() && !cutsceneHidden) {
            DrawTopHudPill(net, world);
        }

        // 4. Draw & handle active overlay menu
#ifndef GCIV_PAYLOAD_DLL
        if (activeMenu_ == ActiveMenu::Connect) {
            RenderConnectMenu(nowMs, focused, cfg, net);
        } else
#endif
        if (activeMenu_ == ActiveMenu::CoopMain) {
            RenderCoopMainMenu(nowMs, focused, cfg, net, world, ride, studio);
        } else if (activeMenu_ == ActiveMenu::CharStudio) {
            RenderCharStudioMenu(nowMs, focused, net, studio);
        }

        // 5. Draw Toast Notification Queue
        if (!cutsceneHidden) DrawToasts(nowMs);
    }

private:
    using ToastItem = ui::Toast;
    using MenuRow   = ui::Row;

    bool IsGameWindowFocused() const {
        HWND fg = GetForegroundWindow();
        if (!fg) return false;
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        return fgPid == GetCurrentProcessId();
    }

    bool WasKeyJustPressed(int vk) {
        if (vk < 0 || vk >= 256) return false;
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool just = down && !prevKeyDown_[vk];
        prevKeyDown_[vk] = down;
        return just;
    }

    bool GetNormalizedMouse(float& mx, float& my) const {
        HWND fg = GetForegroundWindow();
        if (!fg) return false;
        POINT pt{};
        RECT rc{};
        if (!GetCursorPos(&pt) || !ScreenToClient(fg, &pt) || !GetClientRect(fg, &rc)) return false;
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0) return false;
        mx = static_cast<float>(pt.x) / static_cast<float>(w);
        my = static_cast<float>(pt.y) / static_cast<float>(h);
        return (mx >= 0.0f && mx <= 1.0f && my >= 0.0f && my <= 1.0f);
    }

    void OpenMenu(ActiveMenu m) {
        activeMenu_   = m;
        selectedIdx_  = 0;
        editingField_ = -1;
    }

    void ToggleMenu(ActiveMenu m) {
        if (activeMenu_ == m) CloseMenu();
        else OpenMenu(m);
    }

    void LockControls() {
        iv::SetPlayerControl(iv::GetPlayerId(), false);
        iv::SetCameraControlsDisabledWithPlayerControls(true);
        controlsLocked_ = true;
    }

    void ReleaseControlsIfNeeded() {
        if (controlsLocked_) {
            iv::SetPlayerControl(iv::GetPlayerId(), true);
            iv::SetCameraControlsDisabledWithPlayerControls(false);
            controlsLocked_ = false;
        }
    }

    // Generic panel renderer with keyboard & mouse hover/click interaction
    // Returns: action (0=none, 1=enter/click, -1=left, +1=right, 2=close)
    int DrawPanelAndNavigate(bool focused, const char* title, const std::string& subtitle,
                             const std::vector<MenuRow>& rows, const char* footerHint,
                             float panelX, float panelY, float panelW) {
        const float headerH = ui::kHeaderH;
        const float rowH    = ui::kRowH;
        const int   count   = static_cast<int>(rows.size());
        if (count <= 0) return 0;
        selectedIdx_ = std::clamp(selectedIdx_, 0, count - 1);

        int action = 0;

        // Keyboard navigation (when not actively typing text)
        if (focused && editingField_ < 0) {
            if (WasKeyJustPressed(VK_UP)) {
                selectedIdx_ = (selectedIdx_ - 1 + count) % count;
            } else if (WasKeyJustPressed(VK_DOWN)) {
                selectedIdx_ = (selectedIdx_ + 1) % count;
            } else if (WasKeyJustPressed(VK_LEFT)) {
                action = -1;
            } else if (WasKeyJustPressed(VK_RIGHT)) {
                action = 1;
            } else if (WasKeyJustPressed(VK_RETURN)) {
                action = 10;
            } else if (WasKeyJustPressed(VK_ESCAPE) || WasKeyJustPressed(VK_BACK)) {
                return 2;
            }
        }

        // Mouse hover + click
        float mx = -1.0f, my = -1.0f;
        bool lmbClick = focused && WasKeyJustPressed(VK_LBUTTON);
        if (focused && editingField_ < 0 && GetNormalizedMouse(mx, my)) {
            if (mx >= panelX && mx <= panelX + panelW) {
                float rowsTop = panelY + headerH;
                for (int i = 0; i < count; ++i) {
                    float ry = rowsTop + i * rowH;
                    if (my >= ry && my < ry + rowH) {
                        if (mx != lastMouseX_ || my != lastMouseY_) {
                            selectedIdx_ = i;
                        }
                        if (lmbClick) {
                            selectedIdx_ = i;
                            action = 10;
                        }
                        break;
                    }
                }
            }
            lastMouseX_ = mx;
            lastMouseY_ = my;
        }

        ui::PanelSpec spec;
        spec.title = title;
        spec.subtitle = subtitle;
        spec.footer = footerHint;
        spec.x = panelX; spec.y = panelY; spec.w = panelW;
        ui::Panel(spec, rows, selectedIdx_);

        return action;
    }

#ifndef GCIV_PAYLOAD_DLL
    // --- F9 Connect Menu ---
    void RenderConnectMenu(uint32_t nowMs, bool focused, ClientConfig& cfg, NetClient& net) {
        // Active inline text editing
        if (editingField_ >= 0 && focused) {
            PollTextEditKeys(cfg);
        }

        std::string ipDisp   = (editingField_ == 0) ? (editBuf_ + "_") : cfg.serverIp;
        std::string portDisp = (editingField_ == 1) ? (editBuf_ + "_") : std::to_string(cfg.serverPort);
        std::string userDisp = (editingField_ == 2) ? (editBuf_ + "_") : cfg.username;

        std::string statusLine = net.GetStatusText();
        if (net.IsConnected()) {
            char buf[96] = {};
            std::snprintf(buf, sizeof(buf), "%s | Ping: %ums | ID #%u",
                          net.IsHost() ? "HOST" : "PARTNER",
                          static_cast<unsigned>(net.GetPingMs()),
                          static_cast<unsigned>(net.GetLocalPlayerId()));
            statusLine = buf;
        }

        std::vector<MenuRow> rows = {
            { "Server IP / Host",   ipDisp,                                        false, false },
            { "Server Port",        portDisp,                                      false, false },
            { "Username",           userDisp,                                      false, false },
            { "Auto-Connect",       cfg.autoConnect ? "ON" : "OFF",                false, false },
            { net.IsConnected() || net.IsConnecting() ? "Disconnect" : "Connect to Server",
              net.IsConnected() ? "[ONLINE]" : (net.IsConnecting() ? "[...]" : "[ENTER]"),
              true, false },
            { "Save Config",        "GrandCoopIV.ini",                             false, false },
            { "Close Menu",         "[F9 / ESC]",                                  false, false },
        };

        const char* hint = (editingField_ >= 0)
            ? "Type value | ENTER: Save | ESC: Cancel"
            : "UP/DOWN: Select | ENTER: Edit/Run | F9: Close";

        int act = DrawPanelAndNavigate(focused, "GRAND COOP IV - CONNECT", statusLine, rows, hint, 0.04f, 0.14f, 0.33f);
        if (act == 2) { CloseMenu(); return; }

        if (act == 10) {
            switch (selectedIdx_) {
                case 0: BeginTextEdit(0, cfg.serverIp); break;
                case 1: BeginTextEdit(1, std::to_string(cfg.serverPort)); break;
                case 2: BeginTextEdit(2, cfg.username); break;
                case 3:
                    cfg.autoConnect = !cfg.autoConnect;
                    cfg.Save();
                    break;
                case 4:
                    if (net.IsConnected() || net.IsConnecting()) {
                        net.Disconnect(true);
                        PushToast("Disconnected from server.");
                    } else {
                        cfg.Save();
                        uint8_t ep = static_cast<uint8_t>(IVHooks::Instance().GetCurrentEpisodeMemory());
                        if (net.Connect(cfg.serverIp, cfg.serverPort, cfg.username, ep)) {
                            PushToast("Connecting to " + cfg.serverIp + ":" + std::to_string(cfg.serverPort) + "...");
                        } else {
                            PushToast(net.GetStatusText());
                        }
                    }
                    break;
                case 5:
                    cfg.Save();
                    PushToast("Saved GrandCoopIV.ini");
                    break;
                case 6:
                    CloseMenu();
                    break;
                default: break;
            }
        } else if ((act == -1 || act == 1) && selectedIdx_ == 3) {
            cfg.autoConnect = !cfg.autoConnect;
            cfg.Save();
        }
        (void)nowMs;
    }
#endif // !GCIV_PAYLOAD_DLL

    // --- F7 Grand Coop IV Main Menu ---
    void RenderCoopMainMenu(uint32_t nowMs, bool focused, ClientConfig& cfg, NetClient& net,
                            WorldSync& world, PartnerRide& ride, CharStudio& studio) {
        bool conn   = net.IsConnected();
        bool isHost = net.IsHost();

        char sub[96] = {};
        if (conn) {
            std::snprintf(sub, sizeof(sub), "%s | Players: %u | Veh: %u | Ping: %ums",
                          isHost ? "MISSION HOST" : "CO-OP PARTNER",
                          static_cast<unsigned>(world.GetRemotePlayers().size() + 1),
                          static_cast<unsigned>(world.GetSyncedVehicleCount(isHost)),
                          static_cast<unsigned>(net.GetPingMs()));
        } else {
            std::snprintf(sub, sizeof(sub), "Offline - Press F9 to Connect");
        }

        std::vector<MenuRow> rows = {
            { "Co-op Ride / Wingman",   "[F8]",                                    true,  !conn || isHost },
            { "Partner Character Studio", isHost ? "Partners Only" : "[F6]",       false, conn && isHost },
            { isHost ? "Pass Mission Host Role" : "Claim Mission Host Role",
              conn ? "[ENTER]" : "Offline",                                        false, !conn },
            { "Teleport to Host",       "[F10]",                                   false, !conn || isHost },
            { "Summon All Players",     conn ? "[ENTER]" : "Offline",              false, !conn },
            { "Swap Driver / Passenger","",                                        false, false },
            { "Unfreeze Player",        "[F12]",                                   false, false },
            { "Clean World (Partners)", cfg.cleanWorld ? "ON" : "OFF",             false, false },
            { "Cutscene Sync",          cfg.cutsceneSync ? "ON" : "OFF",           false, false },
            { "Partner Top HUD",        cfg.partnerHud ? "ON" : "OFF",             false, false },
            { "Auto-Follow Host",       cfg.autoFollowHost ? "ON" : "OFF",         false, false },
            { "Connection Menu",        "[F9]",                                    false, false },
            { "Clear Wanted (All Players)", conn ? "[ENTER]" : "Offline",          false, !conn },
        };

        int act = DrawPanelAndNavigate(focused, "GRAND COOP IV", sub, rows,
                                       "UP/DOWN: Select | LEFT/RIGHT/ENTER: Toggle | F7: Close",
                                       0.04f, 0.12f, 0.34f);
        if (act == 2) { CloseMenu(); return; }

        if (act == 10 || act == -1 || act == 1) {
            bool toggle = (act == -1 || act == 1);
            switch (selectedIdx_) {
                case 0:
                    if (!toggle) { CloseMenu(); ride.TriggerRideAlong(net, world, nowMs); }
                    break;
                case 1:
                    if (!toggle && studio.CanOpenStudio(conn, isHost)) {
                        OpenMenu(ActiveMenu::CharStudio);
                    }
                    break;
                case 2:
                    if (!toggle && conn) {
                        HostSwapReqPayload req{};
                        req.mode = isHost ? 1 : 0; // 1=PASS, 0=CLAIM
                        net.SendReliable(MsgType::HostSwapReq, req);
                        PushToast(isHost ? "Passing Mission Host role..." : "Claiming Mission Host role...");
                    }
                    break;
                case 3:
                    if (!toggle) { CloseMenu(); ride.TeleportToHost(net, world, nowMs); }
                    break;
                case 4:
                    if (!toggle) { CloseMenu(); ride.SummonAllPlayers(net, world); }
                    break;
                case 5:
                    if (!toggle) { CloseMenu(); ride.SwapDriverPassengerSeats(net, world); }
                    break;
                case 6:
                    if (!toggle) { CloseMenu(); ride.UnfreezePlayer(); }
                    break;
                case 7:
                    cfg.cleanWorld = !cfg.cleanWorld; cfg.Save(); break;
                case 8:
                    cfg.cutsceneSync = !cfg.cutsceneSync; cfg.Save(); break;
                case 9:
                    cfg.partnerHud = !cfg.partnerHud; cfg.Save(); break;
                case 10:
                    cfg.autoFollowHost = !cfg.autoFollowHost; cfg.Save(); break;
                case 11:
                    if (!toggle) {
#ifdef GCIV_PAYLOAD_DLL
                        CloseMenu();
                        if (openConnectMenuFn_) openConnectMenuFn_();
#else
                        OpenMenu(ActiveMenu::Connect);
#endif
                    }
                    break;
                case 12:
                    if (!toggle && conn) {
                        world.ClearWantedAll(net, nowMs);
                        PushToast("Cleared wanted level for all players");
                    }
                    break;
                default: break;
            }
        }
    }

    // --- F6 Partner Character Studio UI ---
    void RenderCharStudioMenu(uint32_t nowMs, bool focused, NetClient& net, CharStudio& studio) {
        const auto& prof = studio.GetLocalProfile();
        const CharPreset* presets = (prof.gender == 1) ? kFemalePresets : kMalePresets;

        char compVal[48] = {};
        std::snprintf(compVal, sizeof(compVal), "< %s: D%u / T%u >",
                      kComponentNames[selectedComp_],
                      static_cast<unsigned>(prof.compDraw[selectedComp_]),
                      static_cast<unsigned>(prof.compTex[selectedComp_]));

        char propVal[48] = {};
        if (prof.propDraw[selectedProp_] < 0) {
            std::snprintf(propVal, sizeof(propVal), "< %s: None >", kPropNames[selectedProp_]);
        } else {
            std::snprintf(propVal, sizeof(propVal), "< %s: #%d >",
                          kPropNames[selectedProp_], static_cast<int>(prof.propDraw[selectedProp_]));
        }

        std::vector<MenuRow> rows = {
            { "Character Mode",     prof.enabled ? "Custom MP" : "Story Protagonist", false, false },
            { "Gender",             prof.gender == 1 ? "< Female >" : "< Male >",     false, false },
            { "Liberty City Preset",std::string("< ") + presets[selectedPreset_].name + " >", false, false },
            { "Component Slot",     std::string("< ") + kComponentNames[selectedComp_] + " >", false, false },
            { "Component Drawable", compVal,                                          false, false },
            { "Component Texture",  std::string("< Tex ") + std::to_string(prof.compTex[selectedComp_]) + " >", false, false },
            { "Prop Slot",          std::string("< ") + kPropNames[selectedProp_] + " >", false, false },
            { "Prop Variation",     propVal,                                          false, false },
            { "Randomize Outfit",   "[ENTER]",                                        false, false },
            { "Save & Sync Profile","[ENTER]",                                        true,  false },
            { "Close Studio",       "[F6 / ESC]",                                     false, false },
        };

        int act = DrawPanelAndNavigate(focused, "PARTNER CHARACTER STUDIO",
                                       "Partners Only | Saved per username on server",
                                       rows,
                                       "LEFT/RIGHT: Change | ENTER: Apply/Save | F6: Close",
                                       0.04f, 0.12f, 0.36f);
        if (act == 2) { CloseMenu(); return; }

        int dir = (act == -1) ? -1 : ((act == 1 || act == 10) ? 1 : 0);
        if (dir == 0) return;

        switch (selectedIdx_) {
            case 0:
                if (prof.enabled) studio.SetUseStoryProtagonist();
                else studio.SetGender(prof.gender);
                break;
            case 1:
                studio.SetGender(prof.gender == 0 ? 1 : 0);
                break;
            case 2:
                selectedPreset_ = (selectedPreset_ + dir + 5) % 5;
                studio.ApplyPreset(selectedPreset_);
                break;
            case 3:
                selectedComp_ = (selectedComp_ + dir + 11) % 11;
                break;
            case 4:
                studio.StepComponentDrawable(selectedComp_, dir);
                break;
            case 5:
                studio.StepComponentTexture(selectedComp_, dir);
                break;
            case 6:
                selectedProp_ = (selectedProp_ + dir + 3) % 3;
                break;
            case 7:
                studio.StepProp(selectedProp_, dir);
                break;
            case 8:
                if (act == 10) studio.Randomize();
                break;
            case 9:
                if (act == 10) studio.SaveAndSync(net);
                break;
            case 10:
                if (act == 10) CloseMenu();
                break;
            default: break;
        }
        (void)nowMs;
    }

    // --- Partner Top HUD Pill ---
    void DrawTopHudPill(const NetClient& net, const WorldSync& world) {
        const bool isHost = net.IsHost();
        const float pillW = isHost ? 0.34f : 0.44f;
        const float pillH = 0.032f;
        const float pillX = 0.5f - pillW * 0.5f;
        const float pillY = 0.012f;

        uint8_t ar = 255, ag = 255, ab = 255;
        IVHooks::Instance().GetEpisodeAccent(ar, ag, ab);
        ui::Strip(pillX, pillY, pillW, pillH, 230);
        if (isHost) {
            unsigned playerCount = static_cast<unsigned>(world.GetRemotePlayers().size() + 1);
            char line[128] = {};
            std::snprintf(line, sizeof(line), "HOST  |  %u %s  |  %ums  |  [F7] Menu",
                          playerCount,
                          playerCount == 1 ? "Player" : "Players",
                          static_cast<unsigned>(net.GetPingMs()));
            ui::TextCentre(0.5f, pillY + 0.007f, 0.19f, 0.29f, 255, 255, 255, 255, line);
            return;
        }

        // Partner pill: Host HP/Armor mini-bars + Mission Hint + [F8] Ride

        const RemotePlayer* host = world.GetHostRemotePlayer();
        int hpPct = 100, armPct = 0;
        std::string hostName = "Host";
        if (host) {
            hostName = host->username.substr(0, 12);
            if (host->hasState) {
                int rawHp = static_cast<int>(host->state.health);
                if (host->state.flags & PF_DEAD) hpPct = 0;
                else hpPct = (rawHp > 100) ? std::clamp(rawHp - 100, 0, 100) : std::clamp(rawHp, 0, 100);
                armPct = std::clamp(static_cast<int>(host->state.armor), 0, 100);
            }
        }

        std::string hint = "Free Roam";
        if (world.HasWorldState() && world.GetLastWorldState().missionHint[0] != '\0') {
            char hbuf[49] = {};
            std::memcpy(hbuf, world.GetLastWorldState().missionHint, 48);
            hint = hbuf;
        }

        ui::TextLeft(pillX + 0.010f, pillY + 0.007f, 0.18f, 0.27f, 255, 255, 255, 255, hostName.c_str());

        // Host HP bar (green) & Armor bar (cyan)
        float barX = pillX + 0.082f;
        float barW = 0.068f;
        ui::Rect(barX, pillY + 0.009f, barW, 0.006f, 40, 46, 58, 220);
        ui::Rect(barX, pillY + 0.009f, barW * (hpPct / 100.0f), 0.006f, 74, 222, 128, 245);
        ui::Rect(barX, pillY + 0.018f, barW, 0.005f, 40, 46, 58, 220);
        ui::Rect(barX, pillY + 0.018f, barW * (armPct / 100.0f), 0.005f, 56, 189, 248, 245);

        char mid[96] = {};
        std::snprintf(mid, sizeof(mid), "%s  |  %ums", hint.c_str(), static_cast<unsigned>(net.GetPingMs()));
        ui::TextLeft(barX + barW + 0.012f, pillY + 0.007f, 0.17f, 0.27f, 232, 238, 246, 245, mid);

        ui::TextRight(pillX + pillW - 0.010f, pillY + 0.007f, 0.17f, 0.27f, ar, ag, ab, 255, "[F8] Ride");
    }

    // --- Toast Notification Stack ---
    void DrawToasts(uint32_t nowMs) { ui::ToastStack(toasts_, nowMs); }

#ifndef GCIV_PAYLOAD_DLL
    // --- Inline Text Field Editing (F9 Connect Menu) ---
    void BeginTextEdit(int fieldIdx, const std::string& initial) {
        editingField_ = fieldIdx;
        editBuf_      = initial;
        // Snapshot current key states so opening Enter isn't re-consumed
        for (int k = 0; k < 256; ++k) {
            prevKeyDown_[k] = (GetAsyncKeyState(k) & 0x8000) != 0;
        }
    }

    void PollTextEditKeys(ClientConfig& cfg) {
        if (WasKeyJustPressed(VK_ESCAPE)) {
            editingField_ = -1;
            return;
        }
        if (WasKeyJustPressed(VK_RETURN)) {
            if (editingField_ == 0 && !editBuf_.empty()) {
                cfg.serverIp = ClientConfig::Trim(editBuf_).substr(0, 63);
            } else if (editingField_ == 1) {
                int p = std::atoi(editBuf_.c_str());
                if (p >= 1 && p <= 65535) cfg.serverPort = static_cast<uint16_t>(p);
            } else if (editingField_ == 2) {
                cfg.username = ClientConfig::SanitizeUsername(editBuf_);
            }
            cfg.Save();
            editingField_ = -1;
            return;
        }
        if (WasKeyJustPressed(VK_BACK)) {
            if (!editBuf_.empty()) editBuf_.pop_back();
            return;
        }

        bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        size_t maxLen = (editingField_ == 1) ? 5 : ((editingField_ == 2) ? 24 : 48);

        // Digits 0..9 + numpad
        for (int d = 0; d <= 9; ++d) {
            if (WasKeyJustPressed('0' + d) || WasKeyJustPressed(VK_NUMPAD0 + d)) {
                if (editBuf_.size() < maxLen) editBuf_.push_back(static_cast<char>('0' + d));
            }
        }
        if (editingField_ == 1) return; // Port is digits only

        // Letters A..Z
        for (int c = 'A'; c <= 'Z'; ++c) {
            if (WasKeyJustPressed(c)) {
                if (editBuf_.size() < maxLen) {
                    editBuf_.push_back(static_cast<char>(shift ? c : (c + 32)));
                }
            }
        }
        // Common hostname / username punctuation
        if (WasKeyJustPressed(VK_OEM_PERIOD) || WasKeyJustPressed(VK_DECIMAL)) {
            if (editBuf_.size() < maxLen) editBuf_.push_back('.');
        }
        if (WasKeyJustPressed(VK_OEM_MINUS)) {
            if (editBuf_.size() < maxLen) editBuf_.push_back(shift ? '_' : '-');
        }
        if (editingField_ == 2 && WasKeyJustPressed(VK_SPACE)) {
            if (editBuf_.size() < maxLen) editBuf_.push_back(' ');
        }
    }
#endif // !GCIV_PAYLOAD_DLL

    ActiveMenu            activeMenu_     = ActiveMenu::None;
    int                   selectedIdx_    = 0;
    bool                  controlsLocked_ = false;
    bool                  prevKeyDown_[256]{};
    float                 lastMouseX_     = -1.0f;
    float                 lastMouseY_     = -1.0f;

    int                   editingField_   = -1;
#ifdef GCIV_DEBUG
    bool                  fontPreview_    = false;
#endif
    std::string           editBuf_;

    int                   selectedPreset_ = 0;
    int                   selectedComp_   = 0;
    int                   selectedProp_   = 0;

    std::deque<ToastItem> toasts_;
    std::function<void(const std::string&)> toastForward_;
    volatile uint8_t* uiHiddenOut_ = nullptr;
    OpenConnectMenuFn     openConnectMenuFn_;
};

} // namespace gciv
