/**
 * @file desktop_input.cpp
 * @brief Doplnění událostí myši na X11 a volba ovladače obrazu.
 */
#include "desktop_input.hpp"
#include "imgui_impl_sdl3.h"

namespace ui = ImGui;

namespace desktop {

void revealModal(bool arrived) {
    static ImGuiID seen=0; // Dotaz, který už jednou viděl, se po ručním minimalizování sám nevrací.
    const ImGuiWindow *modal=ui::GetTopMostPopupModal();
    if (!modal) seen=0;
    if (!modal || !modal->Viewport) return;
    const bool fresh=modal->ID!=seen;
    seen=modal->ID;
    const bool minimized=modal->Viewport->Flags&ImGuiViewportFlags_IsMinimized;
    const bool clicked=ui::IsMouseClicked(ImGuiMouseButton_Left);
    // Klik do jiného okna programu, ne do popupu otevřeného nad dotazem (seznam, nabídka).
    const ImGuiViewportP *hovered=GImGui->MouseViewport;
    const bool elsewhere=clicked && hovered && hovered!=modal->Viewport &&
        !(hovered->Window && (hovered->Window->Flags&(ImGuiWindowFlags_Popup|ImGuiWindowFlags_Tooltip)));
    if (!arrived && !elsewhere && !(minimized && (fresh || clicked))) return;
    if (auto *window=SDL_GetWindowFromID(SDL_WindowID(uintptr_t(modal->Viewport->PlatformHandle)))) {
        if (minimized) SDL_RestoreWindow(window);
        SDL_RaiseWindow(window);
    }
}

void X11Drag::reconcile(SDL_Window *window) {
    auto &io=ui::GetIO();
    if (!held || !(io.ConfigFlags&ImGuiConfigFlags_ViewportsEnable) ||
        !(io.BackendFlags&ImGuiBackendFlags_PlatformHasViewports) || SDL_GetWindowRelativeMouseMode(window)) return;
    // Po kliknutí do neaktivního okna může starší SDL vynechat již držené klávesy.
    const auto mods=SDL_GetModState();
    if (mods&SDL_KMOD_CTRL) io.AddKeyEvent(ImGuiMod_Ctrl,true);
    if (mods&SDL_KMOD_SHIFT) io.AddKeyEvent(ImGuiMod_Shift,true);
    if (mods&SDL_KMOD_ALT) io.AddKeyEvent(ImGuiMod_Alt,true);
    if (mods&SDL_KMOD_GUI) io.AddKeyEvent(ImGuiMod_Super,true);
    int x,y;
    if (!SDL_GetWindowPosition(window,&x,&y)) return;
    float gx,gy;
    const auto buttons=SDL_GetGlobalMouseState(&gx,&gy);
    const auto id=SDL_GetWindowID(window);
    SDL_Event motion{};
    motion.type=SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID=id;
    motion.motion.timestamp=SDL_GetTicksNS();
    motion.motion.state=buttons;
    motion.motion.x=gx-x;
    motion.motion.y=gy-y;
    ImGui_ImplSDL3_ProcessEvent(&motion);
    for (Uint8 n=SDL_BUTTON_LEFT;n<=SDL_BUTTON_X2;++n) {
        if (!(held & ~buttons & SDL_BUTTON_MASK(n))) continue;
        SDL_Event up{};
        up.type=SDL_EVENT_MOUSE_BUTTON_UP;
        up.button.windowID=id;
        up.button.timestamp=motion.motion.timestamp;
        up.button.button=n;
        up.button.clicks=1;
        up.button.x=motion.motion.x;
        up.button.y=motion.motion.y;
        if (ImGui_ImplSDL3_ProcessEvent(&up)) held&=~SDL_BUTTON_MASK(n);
    }
}

const char *pickVideo(const VideoChoice &from) {
    const auto given=[](const char *text) { return text && *text; };
    if (given(from.requested) && SDL_strcmp(from.requested,"auto")) return from.requested;
    if (given(from.hint)) return nullptr;
    if (given(from.legacy)) return from.legacy;
    return given(from.display) ? "x11,wayland" : nullptr;
}

bool chooseVideo(const char *requested) {
    if (requested && *requested && SDL_strcmp(requested,"auto"))
        return SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER,requested,SDL_HINT_OVERRIDE);
#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
    const char *picked=pickVideo({nullptr,SDL_GetHint(SDL_HINT_VIDEO_DRIVER),SDL_getenv("SDL_VIDEODRIVER"),SDL_getenv("DISPLAY")});
    if (picked) return SDL_SetHint(SDL_HINT_VIDEO_DRIVER,picked);
#endif
    return true;
}

}
