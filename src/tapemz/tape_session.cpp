/**
 * @file tape_session.cpp
 * @brief Výběr záznamů, popisky a životní cyklus otevřené pásky. Kontrakty jsou v hlavičce.
 */
#include "tape_session.hpp"
#include "controls.hpp"
#include "export.hpp"
#include "session_picker.hpp"
#include "uikit/toolbar.hpp"
#include "uikit/ui_tokens.h"
#include <SDL3/SDL.h>
#include <iterator>
#include <libintl.h>
#include <stdexcept>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;
using tapeui::px;

void FileRows::add(unsigned index) {
    auto table=ui::GetCurrentTable();
    auto clip=table->BgClipRect;
    const auto origin=ui::GetWindowViewport()->Pos;
    const auto top=table->RowPosY1;
    const auto bottom=std::max(table->RowPosY2,top+ui::GetTextLineHeight()+2*ui::GetStyle().CellPadding.y);
    clip.Min.y=std::max(clip.Min.y,top);
    clip.Max.y=std::min(clip.Max.y,bottom);
    if (clip.GetWidth()<=0 || clip.GetHeight()<=0) return;
    ImRect local=clip;
    local.Translate({-origin.x,-origin.y});
    visible.push_back({local,(top+bottom)*.5f-origin.y,index});
    if (!hover || !local.Contains(*hover)) return;
    bool below=hover->y>=visible.back().middle;
    highlight=index+unsigned(below);
    auto draw=ui::GetWindowDrawList();
    const float y=below ? clip.Max.y-px(1) : clip.Min.y+px(1);
    draw->PushClipRect(clip.Min,clip.Max,false);
    draw->AddLine({clip.Min.x,y},{clip.Max.x,y},UI_COL_ACCENT,px(2));
    draw->PopClipRect();
}

void Tape::mark(unsigned index,bool ctrl,bool shift) {
    if (const auto next=change(selected,index,ctrl,shift)) navigate(*next);
}

void Tape::recheck() {
    issues=0;
    for (unsigned i=0;i<doc->count;++i) issues+=doc->entries[i].status!=TAPE_OK;
    if (!SDL_GetCurrentTime(&checked)) checked=0;
}

std::string Tape::checkedAt() const {
    SDL_DateTime at;
    if (!checked || !SDL_TimeToDateTime(checked,&at,true)) return "-";
    char clock[16];
    SDL_snprintf(clock,sizeof clock,"%02d:%02d:%02d",at.hour,at.minute,at.second);
    return clock;
}

void Tape::refilterRows() {
    std::vector<unsigned> visible;
    for (unsigned i=0;i<doc->count;++i) {
        const auto &e=doc->entries[i];
        if (panel==Report ? e.status==TAPE_OK :
            (*filter && !SDL_strcasestr(label(e).c_str(),filter) && !SDL_strcasestr(e.profile,filter))) continue;
        visible.push_back(i);
    }
    const auto next=refilter(std::move(visible),selected);
    if (next!=selected) navigate(next);
    refresh=false;
}

void Tape::sortRows(std::optional<RecordColumn> column,bool descending) {
    unsort();
    reveal=true;
    if (!column || (!descending && (*column==Physical || *column==FileOffset))) return;
    if (*column==Title || *column==Condition) {
        std::vector<std::string> keys(doc->count);
        for (auto i:rows) keys[i]=*column==Title ? label(doc->entries[i]) : tape::status_text(doc->entries[i].status);
        sortBy(keys,descending);
        return;
    }
    std::vector<unsigned> keys(doc->count);
    for (auto i:rows) {
        if (*column==FirstTime) {
            const auto step=tools.deck.firstVisit(i);
            keys[i]=step ? step->begin+1 : descending ? 0u : UINT32_MAX;
        } else keys[i]=recordKey(*doc,i,*column);
    }
    sortBy(keys,descending);
}

std::string Tape::label(const TapeEntry &e) const {
    if (e.speed) return "CMTSPEED";
    if (e.header) {
        char name[69];
        tape_entry_name(&e, jp, name);
        return *name ? name : _("Untitled");
    }
    auto zx=tape::zxName(*doc,bytes,(unsigned)(&e-doc->entries));
    if (!zx.empty()) return zx+"  ("+_("ZX header")+")";
    if (doc->format == TAPE_TZX || doc->format == TAPE_TMZ) {
        std::string title=_(tape_format_block_name(doc->format,e.id));
        if (e.status!=TAPE_OK || e.offset>=bytes.size() || e.size>bytes.size()-e.offset) return title;
        const auto p=bytes.data()+e.offset;
        if (e.id==0x24 && e.size==3) return title+"  x"+std::to_string(p[1]+256u*p[2]);
        const unsigned start=e.id==0x31 ? 3 : e.id==0x21 || e.id==0x30 ? 2 : 0;
        if (start && e.size>start && e.size-start==p[start-1]) {
            title+="  ";
            for (unsigned i=start;i<e.size;++i) {
                if (p[i]>=32 && p[i]<127) title+=char(p[i]);
                else {
                    char value[5];
                    SDL_snprintf(value,sizeof value,"{%02X}",unsigned(p[i]));
                    title+=value;
                }
            }
        }
        return title;
    }
    if (doc->format == TAPE_TAP) return e.id == 0 ? _("ZX header") : _("ZX data");
    if (doc->format == TAPE_WAV) return _("Audio recording");
    return _("Raw bytes");
}

void Tape::applyDraft(Deferred next) {
    if (hexEdit.dirty()) {
        if (writeBytes()) deferred=next;
        else {
            deferred=Deferred::None;
            panel=Hex;
        }
        return;
    }
    editor.commit(*this);
    select(selected,false);
    show(Edit);
    deferred=editor.committing() ? next : Deferred::None;
}

void Tape::collect() {
    if (tools.update()) show(tools.pending.target == tape::Target::Audio || tools.pending.target == tape::Target::Import
                             ? Signal : tools.pending.target == tape::Target::Decode ? Recovery : Export);
    if (tools.pending.target == tape::Target::Import && !tools.result.data.empty()) {
        auto &data = tools.result.data;
        tape::Index index(tape_document_open(data.data(),(uint32_t)data.size(),TAPE_RAW),tape_document_free);
        if (!index || index->format != TAPE_WAV || !index->count || index->entries[0].status != TAPE_OK) {
            tools.result = {};
            tools.result.error = _("Cannot index the decoded audio.");
            show(Signal);
        } else {
            compared = 0;
            original.swap(bytes);
            bytes.swap(data);
            doc.swap(index);
            recheck();
            notices.swap(tools.result.warnings);
            show(Signal);
            tools.begin(*doc,bytes,tape::Target::Audio,0);
        }
    }
}

bool Tape::writeBytes() {
    if (tools.future.valid()) {
        hexEdit.requested=false;
        hexEdit.error=_("Wait for the current operation before editing.");
        return false;
    }
    if (!hexEdit.write(*this)) return false;
    refreshAfterEdit(*this);
    return true;
}

void refreshAfterEdit(Tape &current) {
    current.tools.deck.install({});
    current.tools.result = {};
    current.tools.single = false;
    current.tools.options.choices.clear();
    current.rows.clear();
    current.unsort();
    current.filter[0] = 0;
    const bool whole=current.whole;
    current.select(current.selected,false);
    if (current.panel==Hex) {
        current.whole=whole;
        current.reveal=false;
    }
    current.refresh = true;
    current.recheck();
    if (current.doc->format == TAPE_MZF && current.doc->count > 1)
        current.tools.options.profile = "UNICMT";
}

bool takeRows(Tape &dst,Tape &src,unsigned after) {
    if (src.tools.future.valid() || src.pending()) {
        dst.problem=src.tools.future.valid() ? _("Wait for the current operation before editing.") :
            _("Edit on the source tape has values that were not applied. Apply or discard them first.");
        return false;
    }
    if (src.dragRows.size()>=src.doc->count && src.doc->format!=TAPE_TMZ && src.doc->format!=TAPE_TZX) {
        // MZF, MZT a TAP nemají hlavičku souboru, bez záznamů by nezůstal ani bajt.
        dst.problem=_("The source file would stay empty. Copy the entries without Ctrl and close the source tape instead.");
        return false;
    }
    const auto rows=src.dragRows;
    if (!Editor::moveAfter(dst,src,rows,after)) return false;
    refreshAfterEdit(src);
    return true;
}

std::unique_ptr<Tape> indexed(std::unique_ptr<Tape> t, std::string &error) {
    if (t->bytes.size() > 128u*1024*1024) { error = _("Tape exceeds 128 MiB."); return {}; }
    static uint64_t serial = 0;
    t->identity = ++serial;
    const auto &path = t->path;
    auto dot = path.rfind('.');
    const char *ext = dot == std::string::npos ? "" : path.c_str() + dot;
    TapeFormat hint = TAPE_RAW;
    if (!SDL_strcasecmp(ext, ".tap")) hint = TAPE_TAP;
    for (auto s : {".mzf", ".m12", ".mzt"}) if (!SDL_strcasecmp(ext, s)) hint = TAPE_MZF;
    if (!t->doc) t->doc.reset(tape_document_open(t->bytes.data(), (uint32_t)t->bytes.size(), hint));
    if (!t->doc) {
        error = _("Cannot build the tape index. Check available memory and the 262144 entry limit.");
        return {};
    }
    if (!t->diskHash.empty() && t->doc->format!=TAPE_WAV && t->doc->format!=TAPE_RAW)
        t->bindSource(t->path,t->diskHash);
    // Poloha na pásce není výběr, Delete po otevření nemá co odebrat. Jediný záznam je vybraný hned, není z čeho volit.
    if (t->doc->count>1) t->markNone();
    t->recheck();
    if (!t->doc->count) t->panel = t->doc->format==TAPE_TMZ ? Records : Info;
    if (t->doc->format == TAPE_RAW && !SDL_strcasecmp(ext,".bin")) {
        t->panel = Edit;
        if (t->bytes.size()<=65533) t->bindSource(t->path,tape::fingerprint(t->bytes));
    }
    if (t->doc->format == TAPE_RAW && tape::audio_candidate(t->bytes,ext)) {
        t->panel = Signal;
        t->tools.begin(*t->doc,t->bytes,tape::Target::Import,0);
    }
    if (t->doc->format == TAPE_MZF && t->doc->count == 1) t->tools.options.profile = "ROM-800-NOMINAL";
    if (t->doc->format == TAPE_WAV && !t->issues && t->doc->count) {
        t->panel = Signal;
        t->tools.begin(*t->doc,t->bytes,tape::Target::Audio,0);
    }
    return t;
}

std::unique_ptr<Tape> reloaded(const Tape &old,Transfer &reader,std::string &error) {
    if (old.identity!=reader.owner || old.version!=reader.version || old.path!=reader.path ||
        old.tools.future.valid()) {
        error=_("The tape changed during reload. Your current tape was kept.");
        return {};
    }
    if (!reader.index || reader.index->format!=old.doc->format || reader.digest.empty()) {
        error=_("The file is no longer a tape of the same format. Open it separately to inspect it.");
        return {};
    }
    auto item=std::make_unique<Tape>();
    item->path=reader.path;
    item->diskHash=reader.digest;
    item->bytes.swap(reader.bytes);
    item->doc.swap(reader.index);
    auto next=indexed(std::move(item),error);
    if (!next) return {};
    if (next->issues) {
        error=_("The file contains incomplete or invalid entries. Your current tape was kept.");
        return {};
    }
    next->host=old.host;
    next->jp=old.jp;
    next->nameStyle=old.nameStyle;
    next->showInspector=old.showInspector;
    next->other=old.other;
    if (next->doc->count) {
        next->navigate(std::min(old.selected,next->doc->count-1),false);
        next->unmarked=old.unmarked;
    }
    next->show(old.panel);
    return next;
}

std::string applySession(Tape &t,tape::Session settings) {
    auto &tools=t.tools;
    if (t.dirty()) return _("Save the current markers before opening another session.");
    if (tools.future.valid()) return _("Wait for the current operation before opening a session.");
    auto state=std::make_unique<tape::Session>(std::move(settings));
    auto previous = tools.options;
    tools.options = state->recipe;
    tools.begin(*t.doc,t.bytes,tape::Target::Audio,0);
    tools.options = previous;
    if (!tools.future.valid()) return tools.result.error;
    tools.restoring = std::move(state);
    t.show(Signal);
    return {};
}

std::string loadLabels(const std::string &path,Tape &t) {
    if (t.tools.future.valid()) return _("Wait for the current operation before opening a session.");
    tape::Bytes data;
    auto error=sessionBytes(path,data);
    if (!error.empty()) return error;
    auto next=t.tools.deck.cues;
    error=tape::importLabels(data,*t.doc,next);
    if (error.empty()) t.tools.deck.replaceCues(std::move(next),t.version);
    return error;
}
