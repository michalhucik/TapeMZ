/**
 * @file recovery.cpp
 * @brief Společné volby dekodéru pro dávku i obnovu, vazba nálezů na původní zvuk a sestavení pásky.
 */
#include "tape_colors.hpp"
#include "controls.hpp"
#include "workbench.hpp"
#include "profile_ui.hpp"
#include "uikit/ui_widgets.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "libs/tape_ops/audio_source.hpp"
#include "imgui.h"
#include "libs/wav_analyzer/wav_analyzer_types.h"
#include <libintl.h>
#include <iomanip>
#include <sstream>
#include <locale>
#include <algorithm>

/** @brief Vyhledá překlad jednou vyhodnoceného řetězce. */
#define _(s) gettext(s)
namespace ui = ImGui;

using controls::action;
using controls::beside;

/**
 * @brief Sestaví textové popisky pro import stop v Audacity.
 * @param scan Dokončená analýza se vzorkovací frekvencí větší než nula.
 * @return Vlastněná data UTF-8 s desetinnou tečkou a absolutními sekundami.
 * @throws std::bad_alloc Při vyčerpání paměti.
 */
static tape::Bytes labels(const tape::Result &scan) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(9);
    for (auto &f : scan.findings) {
        stream << double(f.begin)/scan.rate << '\t' << double(f.end)/scan.rate << '\t';
        std::string text = f.format+" "+f.name;
        if (f.copy2) text += " [Copy 2]";
        if (f.damaged) text += " [!] "+f.recovery;
        for (auto &c : text) if ((unsigned char)c < 32) c = ' ';
        stream << text << '\n';
    }
    auto value = stream.str();
    return {value.begin(),value.end()};
}

/**
 * @brief Zobrazí histogram půlperiod a seznam zaváděcích tónů.
 * @param d Dokončený výsledek pro aktuální zvuk.
 * @param deck Přehrávač stejné nahrávky. Kliknutí pozastaví a vybere tón.
 * @param rate Frekvence zdroje, vždy kladná.
 * @pre Aktivní panel ImGui. Chybějící údaje se nezobrazí.
 */
static void diagnostics(const tape::Diagnostics &d,Deck &deck,unsigned rate) {
    if (!controls::fold(_("Pulse histogram and leaders"))) return;
    if (!d.bins.empty()) {
        auto size = ImVec2(std::max(1.f,ui::GetContentRegionAvail().x),ui::GetFontSize()*6);
        auto p = ui::GetCursorScreenPos();
        auto draw = ui::GetWindowDrawList();
        ui::InvisibleButton("##histogram",size);
        draw->AddRectFilled(p,{p.x+size.x,p.y+size.y},TAPE_COL_GRAPH);
        float dx = size.x/d.bins.size();
        float max = std::max(1.f,*std::max_element(d.bins.begin(),d.bins.end()));
        for (size_t i=0; i<d.bins.size(); ++i) if (d.bins[i] > 0) {
            float h = std::max(1.f,size.y*d.bins[i]/max);
            draw->AddRectFilled({p.x+i*dx,p.y+size.y-h},{p.x+(i+1)*dx,p.y+size.y},TAPE_COL_WAVE);
        }
        for (auto v : d.thresholds) {
            float x = p.x+(float)((v-d.minimum)/d.width)*dx;
            if (x >= p.x && x < p.x+size.x)
                draw->AddLine({x,p.y},{x,p.y+size.y},TAPE_COL_RANGE_EDGE,2);
        }
        if (ui::IsItemHovered()) {
            int i = std::clamp((int)((ui::GetIO().MousePos.x-p.x)/dx),0,(int)d.bins.size()-1);
            ui::SetTooltip(_("%.2f to %.2f us: %.0f pulses"),d.minimum+i*d.width,d.minimum+(i+1)*d.width,d.bins[i]);
        }
        ui::TextWrapped(_("%.2f to %.2f us, bin %.1f us, outside %u"),d.minimum,d.minimum+d.width*d.bins.size(),d.width,d.outside);
        for (auto v : d.centers) { ui::TextWrapped(_("Peak %.2f us"),v); }
        for (auto v : d.thresholds) { ui::TextWrapped(_("Estimated threshold %.2f us"),v); }
    }
    if (!d.tones.empty()) controls::note(_("These decisions describe the main scan. Additional passes may recover more programs."));
    if (!d.tones.empty() && ui::BeginTable("tones",5,ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                                         {0,ui::GetFrameHeight()*5})) {
        ui::TableSetupScrollFreeze(0,1);
        for (auto title : {_("Start (s)"),_("Pulses"),_("Mean (us)"),_("Std. dev. (us)"),_("Main scan")}) ui::TableSetupColumn(title);
        ui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin((int)d.tones.size());
        while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
            auto &tone = d.tones[i];
            ui::TableNextRow();
            ui::TableNextColumn();
            ui::PushID(i);
            if (ui::Selectable("##tone",deck.left == tone.first && deck.right == tone.last,ImGuiSelectableFlags_SpanAllColumns))
                deck.selectRange(tone.first,tone.last);
            ui::SameLine(); ui::Text("%.5f",double(tone.first)/rate);
            ui::TableNextColumn(); ui::Text("%u",tone.count);
            ui::TableNextColumn(); ui::Text("%.2f",tone.average);
            ui::TableNextColumn(); ui::Text("%.2f",tone.deviation);
            ui::TableNextColumn();
            const char *status=tone.outcome==WAV_LEADER_DECODED ? _("Record found") :
                               tone.outcome==WAV_LEADER_CONSUMED ? _("Already processed") :
                               tone.outcome==WAV_LEADER_CPM ? _("Inside CPM-TAPE") : _("Rejected");
            ui::TextUnformatted(status);
            if (ui::IsItemHovered()) {
                ui::BeginTooltip();
                ui::TextUnformatted(status);
                ui::TextWrapped(_("Records added: %u"),tone.added);
                if (tone.error!=WAV_ANALYZER_OK) ui::TextUnformatted(_(wav_analyzer_error_string(tone.error)));
                ui::EndTooltip();
            }
            ui::PopID();
        }
        ui::EndTable();
    }
}

/**
 * @brief Vrátí název původu dat pro zobrazení nebo strojové zpracování.
 * @param source Hodnota en_WAV_BYTE_SOURCE.
 * @param csv Při true vrací neměnný klíč CSV bez lokalizace.
 * @return Vypůjčený popisek, pro nerozpoznanou hodnotu označení neznámého zdroje.
 */
static const char *description(unsigned source,bool csv=false) {
    switch (source) {
        case WAV_BYTE_READ: return csv ? "read" : _("Read");
        case WAV_BYTE_COPY2: return csv ? "copy2" : _("Copy 2");
        case WAV_BYTE_PADDING: return csv ? "padding" : _("Zero fill");
        case WAV_BYTE_BAD_CRC: return csv ? "bad_crc" : _("Bad checksum");
        default: return csv ? "unknown" : _("Unknown");
    }
}

/**
 * @brief Umožní poslech mezer a překryvů v posledním výřezu.
 * @param scan Dokončená analýza se souřadnicemi původního WAV.
 * @param deck Přehrávač stejné nahrávky.
 * @pre Aktivní panel ImGui. Prázdný seznam nevyžaduje ovládací prvky.
 * @post Volba řádku zastaví poslech a vybere daný interval.
 */
static void coverage(const tape::Result &scan,Deck &deck) {
    if (scan.intervals.empty()) return;
    unsigned skipped = 0;
    for (auto &v : scan.intervals) if (!v.overlap) skipped += v.last-v.first;
    ui::TextWrapped(_("Outside export: %u frames (%.4f s). Gaps can include silence."),skipped,double(skipped)/scan.rate);
    if (!controls::fold(_("Gaps and overlaps"))) return;
    if (ui::BeginListBox("##gaps",{-1,ui::GetTextLineHeightWithSpacing()*4})) {
        ImGuiListClipper clip;
        clip.Begin((int)scan.intervals.size());
        while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
            auto &v = scan.intervals[i];
            auto name = std::string(v.overlap ? _("Overlap") : _("Gap"))+"   ["+
                        std::to_string(v.first)+", "+std::to_string(v.last)+")";
            ui::PushID(i);
            if (ui::Selectable(name.c_str(),v.first == deck.left && v.last == deck.right))
                deck.selectRange(v.first,v.last);
            ui::PopID();
        }
        ui::EndListBox();
    }
}

/**
 * @brief Ukáže původ všech částí těla vybraného záznamu MZF.
 * @param f Dokončený nález. Bez těla nic nezobrazí.
 * @param[out] data Výstupní CSV při potvrzení uživatelem, jinak beze změny.
 * @return true při vyžádaném exportu, jinak false.
 * @pre Aktivní panel ImGui. Funkce nikdy nemění analyzovanou pásku.
 * @throws std::bad_alloc Nedostatek paměti.
 */
static bool originTable(const tape::Finding &f,tape::Bytes &data) {
    if (f.headerCopy) ui::TextUnformatted(_("Header recovered from copy 2."));
    if (f.sizeRepaired) ui::TextUnformatted(_("Header size estimated from the body."));
    if (f.differences) ui::TextWrapped(_("Copies differ at %u bytes despite valid checksums."),f.differences);
    if (f.origins.empty()) return false;
    ui::TextWrapped(_("Body: %u B, copy 2: %u B, zero fill: %u B"),f.origins.back().last,f.copied,f.filled);
    if (!controls::fold(_("Body byte sources"))) return false;
    if (ui::BeginListBox("##origins",{-1,ui::GetTextLineHeightWithSpacing()*4})) {
        ImGuiListClipper clip;
        clip.Begin((int)f.origins.size());
        while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
            auto &v = f.origins[i];
            ui::Text("[%u, %u)   %u B   %s",v.first,v.last,v.last-v.first,description(v.source));
        }
        ui::EndListBox();
    }
    bool save = action(_("Export byte map..."));
    if (save) {
        std::ostringstream s;
        s.imbue(std::locale::classic());
        s << "first_byte,end_exclusive,source,record_start_frame,record_end_frame\n";
        for (auto &v : f.origins)
            s << v.first << ',' << v.last << ',' << description(v.source,true) << ',' << f.begin << ',' << f.end << '\n';
        auto text = s.str();
        data.assign(text.begin(),text.end());
    }
    return save;
}

void detectorSettings(tape::Options &options,bool batch) {
    const bool expanded=controls::fold(_("Detection and recovery settings"));
#ifdef TAPEMZ_UI_PROBE
    if (batch) probeItem("batchDetection");
#endif
    if (expanded) {
        controls::option(_("Remove DC"), &options.dc);
        controls::also(_("High pass"), &options.highpass);
        controls::also(_("Normalize"), &options.normalize);
        controls::option(_("Schmitt trigger"), &options.schmitt);
        beside("0.25");
        if (action("0.25")) {
            options.schmitt=true;
            options.threshold=.25f;
        }
#ifdef TAPEMZ_UI_PROBE
        if (batch) probeItem("batchThreshold");
#endif
        const tape::Options defaults;
        if (options.schmitt)
            controls::slider(_("Threshold"),&options.threshold,.01f,.95f,"%.2f",defaults.threshold);
        controls::slider(_("Pulse tolerance"),&options.tolerance,.01f,.45f,"%.2f",defaults.tolerance);
        controls::option(_("Measured timing"), &options.exact);
        if (!batch) controls::also(_("Keep unknown intervals"),&options.keepUnknown);
        controls::option(_("Recover header"), &options.recoverHeader);
        controls::also(_("Recover body"), &options.recoverBody);
        controls::also(_("Recover BSD"), &options.recoverBsd);
        controls::hint(_("Recovery can produce incomplete or incorrect data. Verify checksums before use."));
    }
}

const char *Workbench::recovery(const TapeDocument &doc, const tape::Bytes &source) {
    if (future.valid()) return draw(doc,source,0,false);
    if (!result.error.empty()) controls::problem(result.error.c_str());
    if (!doc.rate || !doc.frames || !doc.count || doc.entries[0].status != TAPE_OK) return nullptr;
    auto &s = deck.signal;
    {
        const controls::Form form("source",{_("Channel"),_("Threshold"),_("Pulse tolerance")});
        if (doc.channels == 2) {
            const char *sides[]={_("Left"),_("Right")};
            int side=options.channel==1 ? 1 : 0;
            controls::row(_("Channel"));
            if (ui_segmented("##channel",sides,2,&side)) options.channel=(unsigned)side;
        }
        controls::option(_("Invert polarity"), &options.invert);
        detectorSettings(options,false);
    }
    ui_gap(UI_ROW_GAP);
    auto analyze = [&](unsigned first,unsigned last,bool retry=false) {
        options.from = first;
        options.to = last;
        begin(doc,source,tape::Target::Decode,0,false,retry ? ScanMode::Retry : ScanMode::New);
    };
    if (!scan.rate && !scan.passes.empty()) {
        ui::TextWrapped(_("Saved scan passes: %zu"),scan.passes.size());
        if (action(_("Repeat saved analysis"))) begin(doc,source,tape::Target::Decode,0,false,ScanMode::Replay);
#ifdef TAPEMZ_UI_PROBE
        probeItem("repeatAnalysis");
#endif
    }
    if (action(_("Analyze all"),scan.rate ? UI_BUTTON_DEFAULT : UI_BUTTON_PRIMARY)) analyze(0,doc.frames);
#ifdef TAPEMZ_UI_PROBE
    probeItem("analyzeAll");
#endif
    beside(_("Analyze selection"));
    ui::BeginDisabled(deck.left >= deck.right);
    if (action(_("Analyze selection"))) analyze(deck.left,deck.right);
    ui::EndDisabled();
    if (deck.left < deck.right) {
        ui::Text("[%u, %u)",deck.left,deck.right);
    }
    if (!scan.rate) {
        if (s.rate) ui::TextWrapped(_("Monitor peak %.3f    DC %+.4f    At limits %u"),s.peak,s.dc,s.clipped);
        controls::note(_("Drag across the signal to limit analysis to part of the recording."));
        return nullptr;
    }
    if (scan.findings.empty() && scan.passes.size()==1 &&
        (!scanned.schmitt || scanned.threshold!=.25f)) {
        if (action(_("Retry with Schmitt trigger (0.25)"))) {
            options.schmitt=true;
            options.threshold=.25f;
            analyze(scan.scanFirst,scan.scanLast);
            return nullptr;
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("trySchmitt");
#endif
        controls::note(_("Uses the previous frame range and the current channel, polarity and filter settings."));
    }
    if (s.rate) ui::TextWrapped(_("Monitor peak %.3f    DC %+.4f    At limits %u"),s.peak,s.dc,s.clipped);
    bool inside=deck.left<deck.right && deck.left>=scan.scanFirst && deck.right<=scan.scanLast;
    ui::BeginDisabled(!inside);
    if (action(_("Reanalyze and keep surrounding records"))) analyze(deck.left,deck.right,true);
    ui::EndDisabled();
    controls::note(_("This replaces whole records inside the selection. Analyze selection starts a separate result list."));
    controls::section(_("Result"));
    if (scan.retries) {
        ui::TextWrapped(_("Combined coverage [%u, %u), retries: %u"),scan.scanFirst,scan.scanLast,scan.retries);
        controls::note(_("Pulse diagnostics describe the last selection. Save the combined TMZ separately from the session."));
    }
    ui::TextWrapped(_("Last scan: channel %u, frames [%u, %u), %u pulses, %u leaders"),
             scanned.channel+1,scanned.from,scanned.to,scan.pulses,scan.leaders);
    if (scanned.schmitt) ui::TextWrapped(_("Schmitt threshold: %.2f"),scanned.threshold);
    coverage(scan,deck);
    diagnostics(scan.diagnostics,deck,scan.rate);
    for (auto &warning : scan.warnings) controls::note(warning.c_str());
    if (scan.findings.empty()) {
        controls::note(_("No records detected. Check the channel, polarity and detection settings."));
        return nullptr;
    }
    if (ui::BeginTable("findings",6,ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                       ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInner,{0,ui::GetFrameHeight()*(1.15f+float(std::min<size_t>(scan.findings.size(),5)))})) {
        ui::TableSetupScrollFreeze(0,1);
        for (auto col : {_("Start (s)"),_("Type"),_("Name"),_("Header"),_("Body"),_("Status")})
            ui::TableSetupColumn(col);
        ui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin((int)scan.findings.size());
        while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
            auto &f = scan.findings[i];
            ui::TableNextRow();
            ui::TableNextColumn();
            ui::PushID(i);
            if (ui::Selectable("##record",i == finding,ImGuiSelectableFlags_SpanAllColumns)) {
                finding = i;
                deck.selectRange(f.begin,f.end);
            }
            ui::SameLine(); ui::Text("%.4f",double(f.begin)/scan.rate);
            for (auto str : {&f.format,&f.name,&f.header,&f.body}) {
                ui::TableNextColumn();
                ui::TextUnformatted(str->c_str());
            }
            ui::TableNextColumn();
            ui::TextUnformatted(f.block.empty() ? _("Unavailable") : f.damaged ? _("Check data") :
                                f.copy2 ? _("Copy 2") : f.raw ? _("Raw") : _("Decoded"));
            ui::PopID();
        }
        ui::EndTable();
    }
    if (finding >= 0) {
        auto &f = scan.findings[finding];
        ui::TextWrapped(_("Scan pass %u, source channel %u"),f.pass,f.channel+1);
        ui::TextWrapped(_("Frames [%u, %u)    Short / long: %.2f / %.2f us"),f.begin,f.end,f.shortUs,f.longUs);
        if (f.damaged || f.copy2) ui::TextWrapped("%s",f.recovery.c_str());
        if (f.expected) ui::TextWrapped(_("Read %u of %u bytes"),f.recovered,f.expected);
        if (originTable(f,output)) return "byte-map.csv";
    }
    if (action(_("Export labels..."))) {
        output = labels(scan);
        return "labels.txt";
    }
    controls::note(_("TMZ contains the listed records. Gaps, waveform and timing may change. Check damaged records and second copies."));
    controls::check(_("I have reviewed the results"), &reviewed);
    ui::BeginDisabled(!reviewed || scan.data.empty());
    if (action(_("Open as TMZ"))) derived = scan.data;
    beside(_("Save TMZ as..."));
    bool save = action(_("Save TMZ as..."),UI_BUTTON_PRIMARY);
    ui::EndDisabled();
    beside(_("Open selected record"));
    ui::BeginDisabled(!reviewed || finding < 0 || scan.findings[finding].block.empty());
    if (action(_("Open selected record"))) derived = tape::decoded_tape(scan.findings,finding);
    ui::EndDisabled();
    if (save) {
        output = scan.data;
        return "decoded.tmz";
    }
    return nullptr;
}
