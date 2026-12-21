/**
 * @file source_choice.cpp
 * @brief Dialogy výběru ze ZIPu a výřezu WAV. Kontrakt je v hlavičce.
 */
#include "source_choice.hpp"
#include "controls.hpp"
#include "question.hpp"
#include "tape_colors.hpp"
#include "uikit/literal.hpp"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <libintl.h>
#include <string>
#include <vector>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;

void ZipChoice::draw(Transfer &reader,std::string &error) {
    const auto title=_("Open from ZIP");
    if (!ui::IsPopupOpen(title)) {
        selected=-1;
        query[0]=0;
        question::open(title);
    }
    auto size=ui::GetWindowViewport()->Size;
    question::place();
    ui::SetNextWindowSize({std::min(size.x*.93f,ui::GetFontSize()*54),size.y*.82f});
    if (!ui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoResize)) return;
    const auto &list=reader.archive->members();
    ui::TextUnformatted(reader.path.c_str());
    if (ui::IsItemHovered()) ui::SetTooltip("%s",reader.path.c_str());
    ui::SetNextItemWidth(-1);
    if (ui::InputTextWithHint("##filter",_("Filter by file name or path"),query,sizeof query)) selected=-1;
#ifdef TAPEMZ_UI_PROBE
    probeItem("zipFilter");
#endif
    std::vector<unsigned> visible;
    for (unsigned i=0;i<list.size();++i)
        if (!*query || SDL_strcasestr(list[i].name.c_str(),query)) visible.push_back(i);
    if (selected<0 && !visible.empty()) selected=int(visible.front());
    bool open=false;
    ui::BeginChild("files",{0,-question::footerHeight(_("Open as new tape"))},ImGuiChildFlags_Borders,ImGuiWindowFlags_HorizontalScrollbar);
    if (visible.empty()) controls::secondary("%s",_("No matching entries."));
    ImGuiListClipper clip;
    clip.Begin(int(visible.size()));
    while (clip.Step()) for (int i=clip.DisplayStart;i<clip.DisplayEnd;++i) {
        const auto idx=visible[i];
        const auto &entry=list[idx];
        ui::PushID(int(idx));
        controls::secondary("%9u B",entry.size);
        ui::SameLine();
        if (tapeui::literalChoice(entry.name.c_str(),selected==int(idx),
                ImGuiSelectableFlags_NoAutoClosePopups|ImGuiSelectableFlags_AllowDoubleClick,
                {ui::CalcTextSize(entry.name.c_str()).x,0})) {
            selected=int(idx);
            open=ui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        }
#ifdef TAPEMZ_UI_PROBE
        if (i==1) probeItem("zipSecond");
#endif
        if (ui::IsItemHovered()) ui::SetTooltip("%s",entry.name.c_str());
        ui::PopID();
    }
    ui::EndChild();
    const auto answer=question::footer(_("Open as new tape"),selected>=0);
    open|=answer==question::Footer::Accept;
#ifdef TAPEMZ_UI_PROBE
    probeDialog("zipOpen");
#endif
    if (answer==question::Footer::Cancel) {
        reader.choose=false;
        reader.archive.reset();
        ui::CloseCurrentPopup();
    } else if (open && selected>=0) {
        if (!reader.openMember(size_t(selected))) error=reader.error;
        ui::CloseCurrentPopup();
    }
    ui::EndPopup();
}

/**
 * @brief Vykreslí přehled jednotlivých kanálů nad zvoleným intervalem velkého WAV.
 * @param o Hotový neprázdný index. Tažením změní kotvu, při zvětšení hranice pohledu.
 * @param w Parametry stejné nahrávky. Kliknutí přesune výřez, tažení určí obě hranice.
 * @pre Aktivní dialog hlavního vlákna, platný neprázdný rozsah pohledu.
 * @post Soubor zůstane zavřený. Extrémy krajních sloupců zahrnují celé dotčené listy.
 */
static void drawOverview(WaveOverview &o,WaveRange &w) {
    const auto p=ui::GetCursorScreenPos();
    const int width=std::max(1,int(ui::GetContentRegionAvail().x));
    const float h=ui::GetFontSize()*2.6f;
    const float height=h*w.channels;
    const unsigned span=o.end-o.begin;
    auto frame=[&](int i) { return o.begin+unsigned(uint64_t(i)*span/width); };
    auto x=[&](unsigned f) { return p.x+float((double(f)-o.begin)*width/span); };
    ui::InvisibleButton("##channels",{float(width),height});
#ifdef TAPEMZ_UI_PROBE
    probeItem("waveChannels");
#endif
    auto draw=ui::GetWindowDrawList();
    const ImVec2 limit{p.x+width,p.y+height};
    draw->PushClipRect(p,limit,true);
    draw->AddRectFilled(p,limit,TAPE_COL_GRAPH);
    if (w.last>w.first && w.last>o.begin && w.first<o.end) {
        const float left=x(std::max(o.begin,w.first));
        const float right=std::max(left+1,x(std::min(o.end,w.last)));
        draw->AddRectFilled({left,p.y},{right,limit.y},TAPE_COL_VIEW);
    }
    for (int i=0;i<width;++i) {
        const auto node=o.bounds(frame(i),std::max(frame(i)+1,frame(i+1)));
        for (unsigned c=0;c<w.channels;++c) {
            const float center=p.y+h*(c+.5f);
            const float top=center-node[c].high*h*.46f;
            const float bottom=center-node[c].low*h*.46f;
            draw->AddRectFilled({p.x+i,top},{p.x+i+1,bottom+1},c ? TAPE_COL_RIGHT : TAPE_COL_LEFT);
        }
    }
    if (w.channels==2) {
        draw->AddText({p.x+3,p.y},IM_COL32_WHITE,"L");
        draw->AddText({p.x+3,p.y+h},IM_COL32_WHITE,"R");
    }
    draw->PopClipRect();
    const unsigned cursor=frame(int(std::clamp(ui::GetIO().MousePos.x-p.x,0.f,float(width))));
    if (ui::IsItemHovered()) {
        ui::SetTooltip("%.3f s / %u",double(cursor)/w.rate,cursor);
        const auto wheel=ui::GetIO().MouseWheel;
        if (wheel && ui::GetIO().KeyCtrl) {
            const unsigned next=wheel>0 ? std::min(span,std::max(o.stride,span/2)) :
                unsigned(std::min<uint64_t>(w.frames,2ull*span));
            const unsigned before=unsigned(uint64_t(cursor-o.begin)*next/span);
            o.begin=std::min(cursor-std::min(cursor,before),w.frames-next);
            o.end=o.begin+next;
        } else if (wheel && ui::GetIO().KeyShift) {
            unsigned step=std::max(1u,span/8);
            o.begin=wheel>0 ? o.begin-std::min(step,o.begin) : o.begin+std::min(step,w.frames-o.end);
            o.end=o.begin+span;
        }
    }
    if (ui::IsItemClicked()) {
        o.anchor=cursor;
        const auto duration=w.last>w.first ? w.last-w.first : std::min({w.rate*60,w.frames,w.capacity()});
        w.first=std::min(cursor,w.frames-duration);
        w.last=w.first+duration;
    }
    if (ui::IsItemActive() && ui::IsMouseDragging(0)) {
        w.first=std::min(cursor,o.anchor);
        w.last=std::max(cursor,o.anchor);
    }
    ui::Text("%.3f s - %.3f s",double(o.begin)/w.rate,double(o.end)/w.rate);
    ui::BeginDisabled(w.first>=w.last);
    if (controls::action(_("Zoom to selection"))) { o.begin=w.first; o.end=w.last; }
#ifdef TAPEMZ_UI_PROBE
    probeItem("rangeZoom");
#endif
    ui::EndDisabled();
    controls::beside(_("Entire file"));
    if (controls::action(_("Entire file"))) { o.begin=0; o.end=w.frames; }
    ui::TextWrapped("%s",_("Click to seek. Drag to select. Ctrl + wheel to zoom."));
}

void chooseRange(Transfer &reader,std::string &error) {
    if (reader.busy() || !reader.choose) return;
    auto title=_("Open recording range");
    if (!ui::IsPopupOpen(title)) question::open(title);
    question::place();
    ui::SetNextWindowSizeConstraints({0,0},{ui::GetWindowViewport()->Size.x*.94f,ui::GetWindowViewport()->Size.y*.93f});
    ui::SetNextWindowSize({std::min(ui::GetWindowViewport()->Size.x*.92f,ui::GetFontSize()*34),0});
    if (!ui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return;
    auto &w=reader.range;
    question::beginBody(_("Open as new WAV"));
    ui::TextWrapped("%s",reader.path.c_str());
    if (w.physical) {
        bool include=w.frames==w.physical;
        ui::TextWrapped(_("Possible interrupted recording: %u complete frames. Use only for PCM16 recordings without trailing metadata. Extra chunks would be treated as sound."),w.physical);
        if (controls::check(_("Include unfinalized frames"),&include)) {
            reader.overview={};
            const bool atEnd=w.last==w.frames;
            w.frames=include ? w.physical : w.declared;
            if (atEnd || w.last>w.frames) w.last=w.frames;
            if (w.first>=w.last || w.last-w.first>w.capacity())
                w.first=w.last-std::min({w.rate*60,w.last,w.capacity()});
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("pcmTail");
#endif
    }
    ui::TextWrapped(_("%u Hz, %u channels, %u bits. Total: %u frames (%.3f s)."),
                    w.rate,w.channels,w.bits,w.frames,double(w.frames)/w.rate);
    ui::TextWrapped(_("Choose up to %u frames (%.3f s). The end frame is excluded."),
                    w.capacity(),double(w.capacity())/w.rate);
    if (!reader.overview.tree.empty()) drawOverview(reader.overview,w);
    else {
        const bool scan=controls::action(_("Scan waveform"));
#ifdef TAPEMZ_UI_PROBE
        probeItem("scanWave");
#endif
        if (scan && reader.start(reader.path,{},w,{},true)) {
            ui::EndChild();
            ui::CloseCurrentPopup();
            ui::EndPopup();
            return;
        }
        if (scan) error=reader.error;
    }
    double start=double(w.first)/w.rate;
    double end=double(w.last)/w.rate;
    {
    const controls::Form form("range",{_("Start (s)"),_("End (s)"),_("First frame"),_("End frame")});
    controls::row(_("Start (s)"));
    if (ui::InputDouble("##start",&start,0,0,"%.6f") && std::isfinite(start))
        w.first=(unsigned)std::round(std::clamp(start*w.rate,0.,double(w.frames)));
    controls::row(_("End (s)"));
    if (ui::InputDouble("##end",&end,0,0,"%.6f") && std::isfinite(end))
        w.last=(unsigned)std::round(std::clamp(end*w.rate,0.,double(w.frames)));
    controls::number(_("First frame"),&w.first,w.frames);
    controls::number(_("End frame"),&w.last,w.frames);
    }
    w.first=std::min(w.first,w.frames);
    w.last=std::min(w.last,w.frames);
    if (controls::action(_("First minute"))) { w.first=0; w.last=std::min({w.rate*60,w.capacity(),w.frames}); }
    controls::beside(_("Last minute"));
    if (controls::action(_("Last minute"))) { w.last=w.frames; w.first=w.frames-std::min({w.rate*60,w.capacity(),w.frames}); }
#ifdef TAPEMZ_UI_PROBE
    probeItem("lastMinute");
#endif
    controls::beside(_("Maximum"));
    if (controls::action(_("Maximum"))) w.last=w.first+std::min(w.frames-w.first,w.capacity());
    bool valid=w.first<w.last && w.last-w.first<=w.capacity();
    if (valid) ui::TextWrapped(_("%u frames, %.3f s. Times in this copy start at zero."),w.last-w.first,double(w.last-w.first)/w.rate);
    else controls::problem(_("Select a non-empty range within the size limit."));
    ui::TextWrapped("%s",_("Only sample data and format are copied. Source metadata and cues stay in the original."));
    ui::EndChild();
    const auto answer=question::footer(_("Open as new WAV"),valid);
#ifdef TAPEMZ_UI_PROBE
    probeDialog("rangeOpen");
#endif
    if (answer==question::Footer::Cancel) {
        reader.choose=false;
        ui::CloseCurrentPopup();
    } else if (answer==question::Footer::Accept) {
        if (!reader.start(reader.path,{},w)) error=reader.error;
        ui::CloseCurrentPopup();
    }
    ui::EndPopup();
}
