/**
 * @file compare_view.cpp
 * @brief Kreslení panelu Compare. Kontrakt je v hlavičce.
 */
#include "compare_view.hpp"
#include "controls.hpp"
#include "libs/tape_ops/catalog.hpp"
#include "uikit/literal.hpp"
#include "uikit/ui_widgets.h"
#include <algorithm>
#include <libintl.h>
#include <memory>
#include <vector>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;

void comparison(Tape &t,const std::vector<std::unique_ptr<Tape>> &tapes) {
    Tape *other = nullptr;
    for (auto &item : tapes) if (item->identity == t.other && item.get() != &t) other = item.get();
    if (!other) t.other = 0;
    bool refresh = false;
    ui::SetNextItemWidth(-1);
    if (ui_combo_begin("##compare",other ? other->filename() : _("Find duplicates in this tape"))) {
        if (ui::Selectable(_("Find duplicates in this tape"),!other)) { t.other = 0; other = nullptr; refresh = true; }
        for (auto &item : tapes) if (item.get() != &t) {
            ui::PushID(item.get());
            if (tapeui::literalChoice(item->path.c_str(),item.get() == other)) {
                t.other = item->identity;
                other = item.get();
                refresh = true;
            }
            ui::PopID();
        }
        ui_combo_end();
    }
    uint64_t right = other ? other->version : 0;
    bool rebuild = refresh || t.version != t.compared || right != t.otherVersion;
    if (rebuild) {
        try {
            t.pairs = tape::compare(t,other);
            t.compared = t.version;
            t.otherVersion = right;
            if (other) t.mismatch = std::mismatch(t.bytes.begin(),t.bytes.end(),other->bytes.begin(),other->bytes.end()).first-t.bytes.begin();
        } catch (const std::exception &e) {
            t.compared = 0;
            ui::TextWrapped("%s",e.what());
            return;
        }
    }
    if (other) {
        if (t.mismatch == t.bytes.size() && t.bytes.size() == other->bytes.size()) ui::TextUnformatted(_("Identical document bytes"));
        else ui::Text(_("First different byte or end: %08Xh    %zu / %zu bytes"),(unsigned)t.mismatch,t.bytes.size(),other->bytes.size());
        auto &a = t.tools.deck;
        auto &b = other->tools.deck;
        if (a.signal.data.empty() || b.signal.data.empty()) {
            ui::TextWrapped("%s",_("Prepare both signals to compare the monitor samples."));
        } else if (a.signal.rate != b.signal.rate) {
            ui::Text(_("Different monitor rates: %u and %u Hz"),a.signal.rate,b.signal.rate);
        } else {
            auto &x = a.signal.data;
            auto &y = b.signal.data;
            if (rebuild || t.leftSignal != a.generation || t.rightSignal != b.generation) {
                t.leftSignal = a.generation;
                t.rightSignal = b.generation;
                t.audioDifference = std::mismatch(x.begin(),x.end(),y.begin(),y.end()).first-x.begin();
            }
            unsigned pos = (unsigned)t.audioDifference;
            if (pos == x.size() && pos == y.size())
                ui::Text(_("Identical U8 monitor signals: %u samples at %u Hz"),pos,a.signal.rate);
            else {
                ui::Text(_("U8 monitor: first difference at sample %u (%.6f s)"),pos,(double)pos/a.signal.rate);
                if (controls::action(_("Locate on both signals"))) {
                    for (auto deck : {&a,&b}) {
                        auto length = (unsigned)deck->signal.data.size();
                        unsigned lo = pos ? pos-1 : 0;
                        deck->selectRange(lo,std::min(length,pos+2));
                        deck->seek(pos);
                    }
                    t.show(Signal);
                    other->show(Signal);
                }
            }
        }
        rebuild |= controls::check(_("Hide identical entries at the same position"),&t.differences);
    } else ui::TextWrapped("%s",_("Each duplicate points to an earlier occurrence. Open another tape to compare documents."));
    if (rebuild) {
        t.visiblePairs.clear();
        for (unsigned i=0; i<t.pairs.size(); ++i) {
            auto &p = t.pairs[i];
            if (p.match == tape::Match::First || (other && t.differences && p.match == tape::Match::Exact && p.left == p.right)) continue;
            t.visiblePairs.push_back(i);
        }
    }
    ui::Text(_("Rows: %zu   (zero-based physical indices)"),t.visiblePairs.size());
    if (!other) other = &t;
    if (ui::BeginTable("pairs",3,ImGuiTableFlags_BordersInner | ImGuiTableFlags_RowBg |
                       ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
        ui::TableSetupScrollFreeze(0,1);
        for (auto col : {_("Current"),_("Comparison"),_("Result")}) ui::TableSetupColumn(col);
        ui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin((int)t.visiblePairs.size());
        auto cell = [&](Tape &source,int i) {
            ui::TableNextColumn();
            if (i < 0) { ui::TextDisabled("-"); return; }
            auto &e = source.doc->entries[i];
            ui::PushID(ui::TableGetColumnIndex());
            auto label = std::to_string(i)+"   "+source.label(e);
            if (tapeui::literalChoice(label.c_str(),source.selected == (unsigned)i,ImGuiSelectableFlags_AllowDoubleClick)) {
                source.select((unsigned)i);
                if (ui::IsMouseDoubleClicked(0)) {
                    source.show(Hex);
                    t.switchTo = source.identity;
                }
            }
            if (ui::IsItemHovered()) ui::SetTooltip(_("%u B at %08Xh   %s"),e.size,e.offset,e.profile);
            ui::PopID();
        };
        while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
            auto &pair = t.pairs[t.visiblePairs[i]];
            ui::TableNextRow();
            ui::PushID(i);
            cell(t,pair.left);
            cell(*other,pair.right);
            ui::TableNextColumn();
            ui::TextUnformatted(tape::match_text(pair.match));
            ui::PopID();
        }
        ui::EndTable();
    }
}
