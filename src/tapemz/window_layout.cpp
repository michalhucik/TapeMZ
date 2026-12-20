/**
 * @file window_layout.cpp
 * @brief Dotazy na monitory a obnova oken po jejich změně.
 */
#include "window_layout.hpp"
#include <algorithm>
#include <memory>

WindowRect belowTitle(WindowRect area) {
    const int inset=area.h>608 ? 40 : 0;
    return {area.x,area.y+inset,area.w,area.h-inset};
}

std::vector<WindowRect> workAreas(bool primary) {
    std::vector<WindowRect> areas;
    int count=0;
    std::unique_ptr<SDL_DisplayID,decltype(&SDL_free)> ids(SDL_GetDisplays(&count),SDL_free);
    for (int i=0;ids && i<count;++i) {
        SDL_Rect rect{};
        if (!SDL_GetDisplayUsableBounds(ids.get()[i],&rect)) continue;
        const WindowRect area{rect.x,rect.y,rect.w,rect.h};
        areas.push_back(primary ? belowTitle(area) : area);
    }
    return areas;
}

std::map<uint64_t,WindowRect> placeWindows(const std::map<uint64_t,SDL_WindowID> &panes,
                                                 SDL_DisplayID arrangeDisplay,bool reset,bool simulateRemoval) {
    std::map<uint64_t,WindowRect> placement;
    SDL_Rect area{};
    const bool arrange=arrangeDisplay && SDL_GetDisplayUsableBounds(arrangeDisplay,&area);
    std::vector<WindowRect> cells;
    if (arrange) {
        cells=belowTitle({area.x,area.y,area.w,area.h}).arrange(panes.size(),reset);
    }
    const auto primaryAreas=workAreas(true);
    auto secondaryAreas=workAreas(false);
    if (simulateRemoval) {
        if (secondaryAreas.empty()) return {};
        auto first=secondaryAreas.front();
        secondaryAreas={{first.x,first.y,701,481}};
    }
    size_t cell=0;
    for (auto [host,id]:panes) {
        const auto index=cell++;
        auto target=id ? SDL_GetWindowFromID(id) : nullptr;
        if (!target) continue;
        if (SDL_GetWindowFlags(target)&(SDL_WINDOW_MINIMIZED|SDL_WINDOW_MAXIMIZED)) {
            if (!arrange) continue;
            SDL_RestoreWindow(target);
            SDL_SyncWindow(target);
        }
        WindowRect before{};
        if (!SDL_GetWindowPosition(target,&before.x,&before.y) ||
            !SDL_GetWindowSize(target,&before.w,&before.h)) continue;
        // Sonda dodá původní polohu mimo zbývající obrazovku, samotná obnova je společná.
        if (simulateRemoval && host) before={secondaryAreas.front().x+2000,0,900,600};
        auto after=arrange ? cells[index] : before.recover(host ? secondaryAreas : primaryAreas);
        if (after==before) continue;
        if (host) placement.emplace(host,after);
        else {
            if (before.w!=after.w || before.h!=after.h) SDL_SetWindowSize(target,after.w,after.h);
            SDL_SetWindowPosition(target,after.x,after.y);
        }
    }
    return placement;
}

WindowRect innerRect(WindowRect area,int offset) {
    const int width=std::max({640,std::min(800,area.w-28),int(area.w*.85f)});
    const int height=std::max({440,std::min(560,area.h-28),int(area.h*.85f)});
    return WindowRect{area.x+offset,area.y+offset,width,height}.fit({area});
}
