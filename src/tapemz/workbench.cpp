/**
 * @file workbench.cpp
 * @brief Asynchronní příprava signálu a export s potvrzením ztrát.
 */
#include "controls.hpp"
#include "worker.hpp"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "profile_ui.hpp"
#include "uikit/ui_widgets.h"
#include "workbench.hpp"
#include "libs/tape_ops/codec.hpp"
#include "libs/tape_ops/audio_source.hpp"
#include "libs/tape_ops/catalog.hpp"
#include "imgui.h"
#include <libintl.h>
#include <chrono>
#include <algorithm>

/** @brief Přeloží text panelu v aktuálním katalogu. Parametr se vyhodnotí jednou. */
#define _(s) gettext(s)
namespace ui = ImGui;
using tape::Target;

Workbench::~Workbench() {
    progress.cancel = true;
    if (future.valid()) future.wait();
}

void Workbench::begin(const TapeDocument &doc, const tape::Bytes &source, Target target,
                      unsigned selected, bool play, ScanMode mode) {
    if (future.valid()) return;
    showResult=false;
    ++generation;
    if (target == Target::Audio) deck.pause();
    pending = mode==ScanMode::Replay && !scan.passes.empty() ? scan.passes.back() : options;
    pending.target = target;
    pending.single = single ? (int)selected : -1;
    progress.entry = 0;
    progress.samples = 0;
    progress.cancel = false;
    result = {};
    accepted = false;
    autoplay = play;
    try {
        future = launchWorker([this, &doc, &source, args=pending, mode] {
            if (mode==ScanMode::Replay && args.target==Target::Decode)
                return tape::replayScan(doc,source,scan.passes,progress);
            auto ready=tape::convert(doc,source,args,progress);
            if (mode==ScanMode::Retry && !progress.cancel && args.target==Target::Decode)
                return tape::retryScan(scan,std::move(ready));
            if (!progress.cancel && args.target!=Target::Audio && args.target!=Target::Decode &&
                args.target!=Target::Import && ready.error.empty()) {
                try {
                    ready.exportJson=tape::exportReport(doc,source,args,ready);
                } catch (const std::bad_alloc &) {
                    // Nedostatek paměti pro popis nesmí zahodit hotový výsledek převodu.
                }
            }
            return ready;
        });
    } catch (const std::exception &e) {
        result.error = e.what();
    }
}

bool Workbench::update() {
    if (future.valid() && future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            result = future.get();
        } catch (const std::exception &e) {
            result.error = e.what();
        }
        if (progress.cancel) { restoring.reset(); result = {}; return false; }
        showResult=pending.target!=Target::Audio && pending.target!=Target::Decode && pending.target!=Target::Import;
        if (!result.error.empty()) { restoring.reset(); return true; }
        if (pending.target == Target::Audio) {
            try { deck.install(std::move(result)); }
            catch (const std::exception &e) {
                restoring.reset();
                result={};
                result.error=e.what();
                return true;
            }
            result = {};
            if (restoring) {
                options = restoring->recipe;
                deck.restoreCues(std::move(restoring->cues));
                deck.left = restoring->left;
                deck.right = restoring->right;
                if (deck.left < deck.right) deck.selectRange(deck.left,deck.right);
                deck.seek(restoring->head);
                scan = {};
                scan.passes=std::move(restoring->passes);
                restoring.reset();
                finding = -1;
                reviewed = false;
            } else if (autoplay) deck.play();
        } else if (pending.target == Target::Decode) {
            scanned = pending;
            scan = std::move(result);
            result = {};
            reviewed = false;
            finding = -1;
        }
    }
    deck.update();
    return false;
}

const char *Workbench::draw(const TapeDocument &doc, const tape::Bytes &source, unsigned selected, bool audio,
                            bool previewKey,bool saveKey) {
    if (future.valid()) {
        if (pending.target == Target::Decode) {
            const char *phases[] = {_("Waiting"),_("Filtering samples"),_("Detecting pulses"),
                                    _("Decoding records"),_("Building diagnostics")};
            ui::TextUnformatted(phases[std::min(4u,progress.entry.load())]);
        } else ui::Text(_("Processing source index %u"), progress.entry.load());
        if (pending.target == Target::Audio || pending.target == Target::Wav)
            ui::Text(_("Rendered: %.2f s"), (double)progress.samples.load()/pending.rate);
        if (controls::action(_("Cancel"))) progress.cancel = true;
        return nullptr;
    }
    const controls::Form form("conversion",{_("Target"),_("Audio format"),_("Sample rate"),_("Machine tag")});
    auto reveal = [&] {
        if (!audio && showResult) {
            if (ui::GetItemRectMax().y>ui::GetWindowPos().y+ui::GetWindowHeight()-3*ui::GetFrameHeightWithSpacing())
                ui::SetScrollHereY(.1f);
            showResult=false;
        }
    };
    auto container = [&] {
        if (!tape::codecs()) return false;
        int choice = (int)options.container;
        const char *names[]{"WAV","FLAC","AIFF","AU"};
        if (!controls::choice(_("Audio format"),&choice,names,4)) return false;
        options.container = (tape::Container)choice;
        return true;
    };
    const char *audioFiles[]{"recording.wav","recording.flac","recording.aiff","recording.au"};
    if (doc.format == TAPE_WAV) {
        if (audio) {
            if (doc.channels > 1) {
                int channel = (int)options.channel + 1;
                if (controls::stepper(_("Channel"),&channel,1,doc.channels,1)) options.channel = channel - 1;
            }
            controls::option(_("Invert polarity"), &options.invert);
            controls::commands();
            if (controls::action(_("Prepare signal"),UI_BUTTON_PRIMARY)) begin(doc,source,Target::Audio,0);
        } else {
            if (container()) result = {};
            controls::note(_("Keeps all channels and the sample rate. Selections and conversions omit auxiliary chunks."));
            if (options.container == tape::Container::Flac || options.container == tape::Container::Aiff)
                controls::note(_("8-bit samples are stored as 16-bit integers."));
            const bool ready=pending.target==Target::Wav && !result.data.empty();
            controls::commands();
            if (controls::action(_("Prepare full recording"),ready ? UI_BUTTON_DEFAULT : UI_BUTTON_PRIMARY)) {
                options.from = options.to = 0;
                begin(doc,source,Target::Wav,0);
            }
            controls::beside(_("Prepare selection"));
            ui::BeginDisabled(deck.left >= deck.right);
            if (controls::action(_("Prepare selection"))) {
                options.from = deck.left;
                options.to = deck.right;
                begin(doc,source,Target::Wav,0);
            }
            ui::EndDisabled();
            if (pending.target == Target::Wav && !result.data.empty()) {
                controls::section(_("Result"));
                controls::line();
                ui::TextWrapped(_("Frames [%u, %u), %zu bytes"),pending.from,pending.to ? pending.to : doc.frames,result.data.size());
                reveal();
                controls::commands();
                if (controls::action(_("Save as..."),UI_BUTTON_PRIMARY) || saveKey) return audioFiles[(int)pending.container];
            }
        }
        if (!result.error.empty()) controls::problem(result.error.c_str());
        return nullptr;
    }
    const Target targets[] = {Target::Wav,Target::Tmz,Target::Mzt,Target::UniCmt,Target::Tap,Target::Tzx};
    const char *names[] = {_("Audio / mono"),"TMZ 1.1","MZT","MZT / UniCMT","ZX TAP","TZX 1.20"};
    const char *files[] = {"tape.wav","tape.tmz","tape.mzt","unicmt.mzt","tape.tap","tape.tzx"};
    bool changed = false;
    if (!audio) {
        changed |= controls::choice(_("Target"), &format, names, IM_ARRAYSIZE(names));
    }
    auto target = audio ? Target::Audio : targets[format];
    if (target == Target::Tmz && doc.format == TAPE_TMZ) {
        changed |= controls::option(_("Upgrade legacy blocks to 46h"),&options.upgrade);
        if (options.upgrade) controls::hint(_("Uses the MZ-800 SANE defaults and 1:1 fallback speed. Other blocks stay in place."));
    }
    changed |= controls::option(_("Selected entry only"), &single);
    if (single) {
        char index[96];
        std::snprintf(index,sizeof index,_("Index %u"),selected);
        controls::hint(index);
        controls::hint(_("Isolated block. The preceding signal level and machine context are not applied."));
    }
    if (doc.format == TAPE_MZF) {
        changed |= profileSettings(options,false);
    }
    if (doc.format == TAPE_MZF || doc.format == TAPE_TAP) {
        int pause = (int)options.pause;
        if (controls::stepper(_("Pause (ms)"),&pause,0,65535,100)) {
            options.pause = (unsigned)pause;
            changed = true;
        }
    }
    if (audio || target == Target::Wav) {
        if (!single && (doc.format == TAPE_TZX || doc.format == TAPE_TMZ)) {
            for (unsigned i=0; i<doc.count; ++i) {
                auto &e = doc.entries[i];
                if (e.id != 0x28) continue;
                auto items = tape::branches(source.data()+e.offset,e.size);
                if (items.empty()) { controls::line(); ui::Text(_("Invalid Select at index %u"),i); continue; }
                auto it = options.choices.find(i);
                unsigned current = it == options.choices.end() ? (unsigned)items.size() : it->second;
                auto caption = std::string(_("Select at index"))+" "+std::to_string(i);
                auto label = [&](unsigned j) {
                    auto &item = items[j];
                    return std::to_string(j+1)+" -> "+std::to_string((int)i+item.offset)+"   "+item.name;
                };
                controls::row(caption.c_str());
                ui::PushID((int)i);
                if (ui_combo_begin("##branch",current < items.size() ? label(current).c_str() : _("Choose a branch"))) {
                    for (unsigned j=0; j<items.size(); ++j) {
                        auto dest = (int)i+items[j].offset;
                        ui::PushID((int)j);
                        ui::BeginDisabled(dest < 0 || dest >= (int)doc.count || dest == (int)i);
                        if (ui::Selectable(label(j).c_str(),current == j)) {
                            options.choices[i] = j;
                            changed = true;
                        }
                        ui::EndDisabled();
                        ui::PopID();
                    }
                    ui_combo_end();
                }
                ui::PopID();
            }
        }
        if (!audio) {
            controls::section(_("Audio"));
            changed |= container();
        }
        controls::row(_("Sample rate"));
        if (ui_combo_begin("##rate",std::to_string(options.rate).c_str())) {
            for (unsigned rate : {44100u,48000u,96000u})
                if (ui::Selectable(std::to_string(rate).c_str(), options.rate == rate)) {
                    options.rate = rate;
                    changed = true;
                }
            ui_combo_end();
        }
        changed |= controls::option(_("Invert polarity"), &options.invert);
        if (!audio && doc.format==TAPE_MZF)
            changed |= controls::option(_("Verify by decoding the exported audio"),&options.verifyAudio);
    }
    if (changed || (single && pending.single != (int)selected)) {
        accepted = false;
        result = {};
    }
    if (!audio) {
        if (target == Target::Wav) controls::note(_("Renders a single linear waveform. Timing is quantized to the selected rate."));
        if (target == Target::Tap) controls::note(_("Only standard ZX blocks are copied. Pauses and control flow are lost."));
        if (target == Target::Mzt || target == Target::UniCmt)
            controls::note(_("Extracts programs in file order. Original pulses, pauses and routing are not stored."));
        if (target == Target::Tzx) controls::note(_("MZ extensions cannot be saved as standard TZX."));
    }
    // Hlavní akce je vždy jen jedna, po hotovém náhledu je jí uložení.
    const bool ready=!audio && !result.data.empty() && target==pending.target;
    controls::commands();
    if (controls::action(audio ? _("Prepare signal") : _("Preview export"),ready ? UI_BUTTON_DEFAULT : UI_BUTTON_PRIMARY) || (!audio && previewKey))
        begin(doc,source,target,selected);
#ifdef TAPEMZ_UI_PROBE
    probeItem(audio ? "prepareAudio" : "previewExport");
#endif
    if (!result.error.empty()) { controls::problem(result.error.c_str()); reveal(); }
    if (audio) {
        if (!deck.signal.data.empty()) {
            controls::beside(_("Release audio"));
            if (controls::action(_("Release audio"))) deck.install({});
            for (auto &w : deck.signal.warnings) controls::note(w.c_str());
        }
        return nullptr;
    }
    if (result.data.empty() || target != pending.target) return nullptr;
    controls::section(_("Result"));
    controls::line();
    ui::TextWrapped(_("Output: %zu bytes"), result.data.size());
    reveal();
    if (result.rate) ui::Text(_("Duration: %.3f s"), (double)result.frames/result.rate);
    if (pending.verifyAudio && target==Target::Wav && doc.format==TAPE_MZF) {
        ui::TextWrapped(_("Decoded programs matching byte for byte: %u"),result.verified);
        if (!result.verificationError.empty())
            ui::TextWrapped(_("Audio verification incomplete: %s"),result.verificationError.c_str());
        else ui::TextWrapped("%s",_("All program headers and bodies match. This does not test a real recorder or ROM."));
    }
    if (!result.upgraded.empty() || !result.legacy.empty()) {
        ui::Text(_("Upgraded: %zu   Kept legacy: %zu"),result.upgraded.size(),result.legacy.size());
        if (controls::fold(_("Upgrade details"))) {
            if (ui::BeginListBox("##upgrade",{-1,ui::GetTextLineHeightWithSpacing()*5})) {
                ImGuiListClipper clip;
                clip.Begin((int)(result.upgraded.size()+result.legacy.size()));
                while (clip.Step()) for (int j=clip.DisplayStart; j<clip.DisplayEnd; ++j) {
                    bool kept = (size_t)j >= result.upgraded.size();
                    unsigned i = kept ? result.legacy[j-result.upgraded.size()] : result.upgraded[j];
                    ui::Text(_("Index %u    %02Xh    %s"),i,doc.entries[i].id,kept ? _("Kept") : _("Converted to 46h"));
                }
                ui::EndListBox();
            }
        }
    }
    if (!result.omitted.empty()) {
        ui::Text(_("Omitted entries: %zu"), result.omitted.size());
        ui::BeginChild("omitted", {0, 4*ui::GetTextLineHeightWithSpacing()}, ImGuiChildFlags_Borders);
        ImGuiListClipper clip;
        clip.Begin((int)result.omitted.size());
        while (clip.Step()) for (int j=clip.DisplayStart; j<clip.DisplayEnd; ++j) {
            unsigned i = result.omitted[j];
            ui::Text(_("Index %u at %08Xh"),i,doc.entries[i].offset);
        }
        ui::EndChild();
    }
    for (auto &warning : result.warnings) controls::note(warning.c_str());
    bool loss = !result.omitted.empty() || !result.warnings.empty() || target == Target::Tap ||
                target == Target::Mzt || target == Target::UniCmt || target == Target::Wav;
    const bool review=loss && !accepted && saveKey;
    if (loss) {
        if (review) ui::SetKeyboardFocusHere();
        controls::line();
        controls::check(_("Accept conversion and listed losses"), &accepted);
        if (review) ui::SetScrollHereY(.65f);
#ifdef TAPEMZ_UI_PROBE
        probeItem("acceptLoss");
#endif
    }
    ui::BeginDisabled(loss && !accepted);
    controls::commands();
    const bool save = controls::action(_("Save as new file..."),UI_BUTTON_PRIMARY) || (saveKey && !review && (!loss || accepted));
#ifdef TAPEMZ_UI_PROBE
    probeItem("saveResult");
#endif
    if (target == Target::Tmz) {
        controls::beside(_("Open as new TMZ"));
        if (controls::action(_("Open as new TMZ"))) derived = result.data;
    }
    ui::EndDisabled();
    return save ? (target == Target::Wav ? audioFiles[(int)pending.container] : files[format]) : nullptr;
}
