/**
 * @file inspector_view.cpp
 * @brief Kreslení podrobností k vybranému záznamu. Kontrakt je v hlavičce.
 */
#include "inspector_view.hpp"
#include "controls.hpp"
#include "hex_view.hpp"
#include "libs/tape_ops/codec.hpp"
#include "save_flow.hpp"
#include "uikit/toolbar.hpp"
#include "uikit/ui_tokens.h"
#include "uikit/ui_widgets.h"
#include <SDL3/SDL.h>
#include <libintl.h>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;
using tapeui::tool;
using controls::captionText;
using controls::hexNumber;
using controls::property;

/** @brief Barva výběru a symbolu kazety na tmavém pozadí. */
static const ImVec4 amber=ui::ColorConvertU32ToFloat4(UI_COL_ACCENT_TEXT);
/** @brief Barva upozornění doplněného slovní diagnózou. */
static const ImVec4 warning=ui::ColorConvertU32ToFloat4(UI_COL_RED_TEXT);

void inspector(SDL_Window *window,Tape &t) {
    if (t.panel==Hex) hexInspector(t);
    if (!t.doc->count) { controls::secondary("%s", _("No blocks")); return; }
    const auto &e = t.doc->entries[t.selected];
    if (t.doc->format == TAPE_TZX || t.doc->format == TAPE_TMZ)
        controls::secondary(_("BLOCK %u"), t.selected);
    else controls::secondary(_("ENTRY %u"), t.selected + 1);
    ui::TextWrapped("%s", t.label(e).c_str());
    ui::TextColored(e.status == TAPE_OK ? ui::ColorConvertU32ToFloat4(UI_COL_GREEN_TEXT) : warning,"%s",tape::status_text(e.status));
    ui::Separator();
    property(_("Entry ID"),std::to_string(t.entryId(t.selected)));
    if (auto slice=t.origin(t.selected); slice.valid()) {
        const auto &path=slice.source->path;
        property(_("Source file"),path.substr(path.find_last_of("/\\")+1));
        if (ui::IsItemHovered())
            ui::SetTooltip("%s\nSHA-256: %s\n%08Xh  +%u B",path.c_str(),slice.source->digest.c_str(),
                           (unsigned)slice.offset,(unsigned)slice.size);
    }
    property(_("Offset"),hexNumber(e.offset,8));
    property(_("Length"),std::to_string(e.size)+" B");
    const auto &deck=t.tools.deck;
    if (!deck.signal.route.empty()) {
        unsigned count=0;
        if (auto visit=deck.firstVisit(t.selected,&count)) {
            captionText(_("First occurrence"));
            property(_("Start (s)"),Deck::axisValue(visit->begin,deck.signal.rate,Deck::Unit::Seconds));
            property(_("Length (s)"),visit->stop ? _("Stop") :
                     Deck::axisValue(visit->end-visit->begin,deck.signal.rate,Deck::Unit::Seconds));
            controls::secondary("%s   [%u, %u)   x%u",_("Samples"),visit->begin,visit->end,count);
        } else property(_("First occurrence"),_("Unavailable"));
    }
    TapeIssue issue{};
    if (t.original.empty() && tape_document_issue(t.doc.get(),t.bytes.data(),(uint32_t)t.bytes.size(),t.selected,&issue)) {
        if (issue.kind==TAPE_ISSUE_LENGTH || issue.kind==TAPE_ISSUE_HEADER) {
            property(_("Expected bytes"),std::to_string(issue.expected));
            property(_("Available bytes"),std::to_string(issue.actual));
        }
        if (issue.kind==TAPE_ISSUE_CHECKSUM)
            ui::TextWrapped("%s",_("XOR covers the flag, payload and checksum. It cannot locate a bad byte."));
        if (t.panel!=Hex && controls::action(_("Inspect issue"))) {
            t.show(Hex);
            t.revealIssue=true;
        }
    }
    if (t.doc->format==TAPE_TZX && e.id==0x40 && e.status==TAPE_OK)
        ui::Text(_("Snapshot: %s, %u bytes"),t.bytes[e.offset+1] ? "SNA" : "Z80",e.size-5);
    auto zx=tape::zxRecord(*t.doc,t.bytes,t.selected);
    if (zx.valid) {
        controls::secondary("%s",t.doc->format==TAPE_TAP ? _("ZX TAP") : _("ZX interpretation"));
        ui::Text(_("Flag: %02Xh"),zx.flag);
        ui::Text(_("Payload: %u bytes"),zx.size);
        ui::TextColored(zx.expected==zx.stored ? amber : warning,_("XOR: %02Xh / %02Xh"),zx.stored,zx.expected);
        if (zx.stored!=zx.expected && controls::action(_("Review XOR"))) t.show(Edit);
        if (zx.header) {
            const char *types[]={_("BASIC"),_("Number array"),_("Character array"),_("Code")};
            ui::TextUnformatted(types[zx.type]);
            ui::Text(_("Expected: %u bytes"),zx.length);
            ui::Text(_("Parameters: %04Xh %04Xh"),zx.first,zx.second);
            auto data=tape::zxRecord(*t.doc,t.bytes,t.selected+1);
            if (!data.valid || data.flag!=255 || data.size!=zx.length)
                ui::TextWrapped("%s",_("No matching data block directly after this header."));
        }
        if (zx.size && controls::action(_("Extract payload"))) {
            auto start=t.bytes.begin()+zx.offset;
            tape::Bytes payload(start,start+zx.size);
            save_as(window,"payload.bin",payload);
        }
    }
    if (e.chunks) {
        controls::secondary("%s",_("BASIC DATA"));
        ui::Text(_("Chunks: %u"),e.chunks);
        if (t.basicVersion!=t.version || t.basicRow!=t.selected) {
            t.basicVersion=t.version;
            t.basicRow=t.selected;
            t.chunk=0;
            t.basic=tape::basicData(t);
        }
        auto &basic=t.basic;
        if (basic.data.empty()) ui::TextWrapped("%s",_("Cannot read the chunks."));
        else {
            ui::Text(_("Data: %zu bytes"),basic.data.size());
            if (basic.unusual) ui::TextWrapped("%s",_("Check chunk IDs. Gaps are not filled and all chunks are kept in tape order."));
            ui::TextWrapped("%s",_("DAT excludes IDs and keeps all 256 bytes per chunk, including padding."));
            if (controls::action(_("Extract DAT"))) {
                auto copy=basic.data;
                save_as(window,"basic.dat",copy);
            }
            ui::SetNextItemWidth(-1);
            int index=(int)t.chunk+1;
            if (ui_stepper_int("##chunk",&index,1,(int)e.chunks,1,nullptr)) t.chunk=(unsigned)index-1;
            ui::Text(_("Chunk ID: %04Xh"),basic.ids[t.chunk]);
            if (controls::action(_("Extract chunk"))) {
                auto start=basic.data.begin()+t.chunk*256;
                tape::Bytes copy(start,start+256);
                save_as(window,"chunk.dat",copy);
            }
        }
    } else if (e.header) {
        auto word = [&](int i) { return e.header[i] + 256u * e.header[i + 1]; };
        ui::Spacing();
        captionText(_("MZF HEADER"));
        property(_("Type"),hexNumber(e.header[0],2));
        property(_("Declared"),std::to_string(word(18))+" B");
        property(_("Actual"),std::to_string(e.body_size)+" B");
        property(_("Start"),hexNumber(word(20),4));
        property(_("Exec"),hexNumber(word(22),4));
        if (e.status == TAPE_END_ADDRESS)
            ui::TextWrapped(_("The size field matches the last address (%04Xh). Check before converting."),word(18));
        if (e.body_size && (e.status == TAPE_END_ADDRESS || e.status == TAPE_SHORT || e.status == TAPE_SIZE))
            if (controls::action(_("Review size..."))) t.show(Edit);
        if (t.doc->format == TAPE_MZF) {
            ui::Separator();
            captionText(_("UNICMT / µs"));
            property(_("Long"),std::to_string(e.pulses[0])+" / "+std::to_string(e.pulses[1]));
            property(_("Short"),std::to_string(e.pulses[2])+" / "+std::to_string(e.pulses[3]));
            if (e.speed && !e.offset) ui::TextWrapped("%s", _("UniCMT ignores the leading speed header."));
        }
        if (e.parts) {
            ui::TextWrapped("%s", e.profile);
            ui::Text(_("Parts    %u"), e.parts);
        }
    }
    if (t.panel != Hex && tool("\uE1F2",_("View bytes"))) {
        t.whole = false;
        t.show(Hex);
    }
}
