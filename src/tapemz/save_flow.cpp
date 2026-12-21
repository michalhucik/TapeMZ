/**
 * @file save_flow.cpp
 * @brief Fronta výběru cest, zápis pásek a ukončení programu.
 */
#include "save_flow.hpp"
#include "browser.hpp"
#include "libs/tape_ops/codec.hpp"
#include "save_target.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <libintl.h>
#include <mutex>
#include <utility>
#define _(text) gettext(text)

/** @brief Výsledek výběru cesty. Zámek chrání předání do hlavní smyčky. */
struct Dialog {
    std::mutex lock; /**< Chrání veškerý stav této struktury. */
    std::string expected; /**< Otisk cíle jen pro potvrzenou náhradu původního obrazu. */
    std::string previous; /**< Původní položka historie pro dohledání, při zrušení se zahodí. */
    uint64_t host=0; /**< Cílové okno pro otevření, platné od browse do převzetí cest. */
    uint64_t identity = 0; /**< Identita dokumentu pro import značek nebo uložení, nula pro export. */
    uint64_t revision = 0; /**< Revize dokumentu při výběru cesty. */
    uint64_t preview = 0; /**< Identita dokumentu s náhledem, jehož data dosud vlastní panel exportu. */
    uint64_t generation = 0; /**< Číslo náhledu při otevření dialogu, platné při nenulovém preview. */
    bool close = false; /**< Po ověřeném zápisu požadováno zavření relace. */
    bool recording = false; /**< Cesta patří výběru cíle nahrávání. */
    bool overwrite = false; /**< Uživatel potvrdil přepsání existujícího cíle path. */
    bool discard = false; /**< Uživatel zvolil zahodit změnu, kterou v původním souboru udělal jiný program. */
    Operation operation=Operation::Export; /**< Co se uživateli ohlásí po zápisu. */
    bool busy = false; /**< Nejvýše jeden aktivní dialog. */
    std::vector<std::string> more; /**< Další cesty při hromadném výběru. */
    std::string path; /**< Kopie výsledné cesty. */
    std::string error; /**< Kopie chyby SDL. */
    std::vector<uint8_t> output; /**< Data exportu, prázdná při otevírání. */
};

/** @brief Stav výběru přežívá přechody mezi snímky. */
static Dialog dialog;

void SDLCALL pathChosen(void *, const char *const *files, int filter) {
    std::lock_guard<std::mutex> guard(dialog.lock);
    dialog.overwrite=filter==browserOverwrite;
    if (!files) dialog.error = SDL_GetError();
    else if (*files) {
        dialog.path=*files;
        while (*++files) dialog.more.emplace_back(*files);
    }
    if (dialog.path.empty()) {
        dialog.previous.clear();
        dialog.output.clear();
        dialog.preview=0;
        dialog.recording = false;
        dialog.identity = 0;
        dialog.close = false;
    }
    dialog.busy = false;
}

void recording_path(SDL_Window *window) {
    const SDL_DialogFileFilter filter = {_("WAV recording"),"wav"};
    {
        std::lock_guard<std::mutex> guard(dialog.lock);
        if (dialog.busy || !dialog.path.empty()) return;
        dialog.busy = true;
        dialog.recording = true;
    }
    choosePath(PathMode::Create,pathChosen,nullptr,window,&filter,1,"cassette.wav");
}

void browse(SDL_Window *window,uint64_t host,const std::string &previous) {
    {
        std::lock_guard<std::mutex> guard(dialog.lock);
        if (dialog.busy || !dialog.path.empty()) return;
        dialog.busy = true;
        dialog.host=host;
        dialog.previous=previous;
    }
    const auto name=std::filesystem::u8path(previous).filename().u8string();
    chooseTape(pathChosen,window,name.c_str(),previous.empty());
}

void browse_labels(SDL_Window *window,const Tape &t) {
    const SDL_DialogFileFilter filter = {_("Audacity labels"),"txt"};
    {
        std::lock_guard<std::mutex> guard(dialog.lock);
        if (dialog.busy || !dialog.path.empty()) return;
        dialog.busy = true;
        dialog.identity = t.identity;
    }
    choosePath(PathMode::Read,pathChosen,nullptr,window,&filter,1,nullptr,false);
}

/**
 * @brief Navrhne přenositelný název pro vytažení programu z pásky.
 * @param entry Vybraná položka s platnou hlavičkou MZF vypůjčenou po dobu volání.
 * @param japanese True pro převod ze znakové sady JP, jinak EU.
 * @return Samostatné jméno s příponou .mzf bez cesty. Chybějící nebo
 * nepoužitelné jméno nahradí program.mzf, názvy zařízení chrání podtržítkem.
 * Stávající příponu .mzf bez ohledu na velikost písmen nepřidává podruhé.
 * @pre Platný index pásky, žádný souběžný zápis. Nemění hlavičku ani soubory.
 * @throws std::bad_alloc Při nedostatku paměti na návrh jména.
 */
static std::string extractName(const TapeEntry &entry,bool japanese) {
    char text[69];
    tape_entry_name(&entry,japanese,text);
    std::string base=text;
    const auto start=base.find_first_not_of(" .");
    if (start==std::string::npos) return "program.mzf";
    base=base.substr(start,base.find_last_not_of(" .")-start+1);
    for (char &c:base)
        if ((unsigned char)c<32 || c==127 || std::strchr("<>:\"/\\|?*",c)) c='_';
    if (base.size()<4 || SDL_strcasecmp(base.c_str()+base.size()-4,".mzf")) base+=".mzf";
    if (!tape::recordingName(base)) base.insert(0,"_");
    return tape::recordingName(base) ? base : "program.mzf";
}

void extract(SDL_Window *window, const TapeEntry &e,bool japanese) {
    const SDL_DialogFileFilter filter = {_("MZF program"), "mzf"};
    {
        std::lock_guard<std::mutex> guard(dialog.lock);
        if (dialog.busy || !dialog.path.empty()) return;
        auto size = tape_entry_mzf(&e, nullptr, 0);
        if (!size) return;
        dialog.operation=Operation::Extract;
        dialog.output.resize(size);
        tape_entry_mzf(&e, dialog.output.data(), size);
        dialog.busy = true;
    }
    const auto name=extractName(e,japanese);
    choosePath(PathMode::Write,pathChosen,nullptr,window,&filter,1,name.c_str());
}

void save_as(SDL_Window *window, const char *name, tape::Bytes &data, const Tape *owner, bool close,
                    const Tape *preview,Operation operation) {
    {
        std::lock_guard<std::mutex> guard(dialog.lock);
        if (dialog.busy || !dialog.path.empty() || data.empty()) return;
        dialog.operation = operation;
        dialog.identity = owner ? owner->identity : 0;
        dialog.revision = owner ? owner->version : 0;
        if (owner && owner->doc->format == TAPE_WAV && !owner->saved) dialog.revision = 1;
        dialog.close = close;
        if (preview) {
            dialog.preview=preview->identity;
            dialog.generation=preview->tools.generation;
            dialog.revision=preview->version;
        } else dialog.output = std::move(data);
        dialog.busy = true;
    }
    choosePath(PathMode::Write,pathChosen, nullptr, window, nullptr, 0, name);
}

void save_revision(SDL_Window *window, Tape &t, bool close,bool copyOnly) {
    auto owner=copyOnly ? nullptr : &t;
    const auto operation=copyOnly ? Operation::SaveCopy : Operation::Save;
    auto format = t.doc->format;
    if (format == TAPE_WAV) {
        if (!t.saved) {
            auto copy = t.bytes;
            save_as(window,saving::suggestedName(t.filename(),format,1,copyOnly).c_str(),copy,owner,close,nullptr,operation);
            return;
        }
        auto &d = t.tools.deck;
        auto data = tape::manifest(*t.doc,t.bytes,{t.tools.options,d.head,d.left,d.right,d.cues,t.tools.scan.passes},
                                   t.nameInSession ? t.filename() : "");
        if (data.empty()) {
            std::lock_guard<std::mutex> guard(dialog.lock);
            dialog.error = _("Cannot save this session. Check the recording and marker names.");
            return;
        }
        const auto name=std::filesystem::u8path(t.filename()).replace_extension(".tmzsession").u8string();
        save_as(window,name.c_str(),data,owner,close,nullptr,operation);
        return;
    }
    auto copy = t.bytes;
    save_as(window,saving::suggestedName(t.filename(),format,t.doc->count,copyOnly).c_str(),copy,owner,close,nullptr,operation);
}

bool saveOriginal(const Tape &t,bool close,bool overwrite) {
    std::lock_guard<std::mutex> guard(dialog.lock);
    if (t.diskHash.empty() || !t.dirty() || t.doc->format==TAPE_WAV || t.doc->format==TAPE_RAW ||
        dialog.busy || !dialog.path.empty()) return false;
    dialog.operation=Operation::Save;
    dialog.output=t.bytes;
    dialog.path=t.path;
    dialog.expected=overwrite ? std::string() : t.diskHash;
    dialog.overwrite=dialog.discard=overwrite;
    dialog.identity=t.identity;
    dialog.revision=t.version;
    dialog.close=close;
    return true;
}

uint64_t savingOwner() {
    std::lock_guard<std::mutex> guard(dialog.lock);
    return dialog.busy && dialog.operation==Operation::Save ? dialog.identity : 0;
}

PickedPath SaveFlow::take() {
    PickedPath p;
    std::string error;
    {
        std::lock_guard<std::mutex> guard(dialog.lock);
        p.path.swap(dialog.path);
        p.expected.swap(dialog.expected);
        p.more.swap(dialog.more);
        if (!p.path.empty()) {
            p.output.swap(dialog.output);
            p.previous.swap(dialog.previous);
            p.host=dialog.host;
            p.owner=std::exchange(dialog.identity,0);
            p.revision=dialog.revision;
            p.preview=std::exchange(dialog.preview,0);
            p.generation=dialog.generation;
            p.operation=dialog.operation;
            p.close=std::exchange(dialog.close,false);
            p.record=std::exchange(dialog.recording,false);
            p.overwrite=std::exchange(dialog.overwrite,false);
            p.discard=std::exchange(dialog.discard,false);
        }
        error=std::exchange(dialog.error,{});
        p.busy=dialog.busy;
    }
    manager.fail(manager.state.focus,Operation::Save,error,{});
    if (!p.path.empty() && p.preview) {
        for (auto &item:manager.state.tapes) if (item->identity==p.preview && item->version==p.revision &&
            item->tools.generation==p.generation && !item->tools.future.valid()) {
            p.output=item->tools.result.data; // Při neúspěchu musí náhled zůstat.
            break;
        }
        if (p.output.empty()) {
            p.path.clear();
            manager.fail(manager.state.focus,Operation::Export,_("The export preview changed or closed. Prepare the export again."),{});
        }
    }
    return p;
}

void SaveFlow::write(PickedPath p) {
    writer.owner=p.owner;
    writer.version=p.revision;
    writer.close=p.close;
    writer.preview=p.preview;
    writer.generation=p.generation;
    writerHost=manager.state.focus;
    for (auto &item:manager.state.tapes) if (p.owner && item->identity==p.owner) {
        writerHost=item->host;
        // Save As na vlastní soubor je obyčejné uložení, cizí změnu nesmí přepsat bez dotazu. Soubor, který mezitím
        // zmizel, Save As založí znovu jako nový.
        std::error_code missing;
        if (p.expected.empty() && !item->diskHash.empty() && saving::sameFile(item->path,p.path) &&
            !p.discard && std::filesystem::exists(std::filesystem::u8path(p.path),missing)) p.expected=item->diskHash;
    }
    operation=p.operation;
    if (!writer.start(p.path,std::move(p.output),{},std::move(p.expected),false,p.overwrite)) {
        manager.fail(writerHost,operation,writer.error,p.path);
        exiting=false;
    } else {
        std::lock_guard<std::mutex> guard(dialog.lock);
        dialog.busy=true;
    }
}

void SaveFlow::finish() {
    if (!writer.poll()) return;
    {
        std::lock_guard<std::mutex> guard(dialog.lock);
        dialog.busy=false;
    }
    auto &state=manager.state;
    auto &tapes=state.tapes;
    const auto target=std::find_if(tapes.begin(),tapes.end(),[&](auto &item) { return writer.owner && item->identity==writer.owner; });
    if (writer.success && writer.preview) for (auto &item:tapes)
        if (item->identity==writer.preview && item->tools.generation==writer.generation && !item->tools.future.valid())
            tape::Bytes{}.swap(item->tools.result.data);
    if (!writer.success && target!=tapes.end() && writer.refused==WriteFailure::Reason::Changed) {
        // Místo chyby se zeptáme v okně pásky, které proto zvedneme.
        (*target)->changedOnDisk={true,writer.close,exiting};
        exiting=false;
        writer.error.clear();
        manager.activate(size_t(target-tapes.begin()));
        state.raise=state.focus=(*target)->host;
    }
    if (writer.success) manager.feedback.ok(state.panes.count(writerHost) ? writerHost : 0,operation);
    else if (writer.error.empty()) manager.feedback.clear(writerHost); // Zrušeno, starší výsledek by mátl.
    if (!writer.success) {
        manager.fail(writerHost,operation,writer.error,writer.path);
        exiting=false;
    } else if (target!=tapes.end()) {
        auto &item=**target;
        if (item.doc->format!=TAPE_WAV || !item.saved) {
            item.path=writer.path;
            if (item.doc->format!=TAPE_WAV) item.diskHash=writer.digest;
            manager.prefs.remember(writer.path);
        }
        item.saved=writer.version;
        if (writer.close && !item.unsaved()) manager.close(size_t(target-tapes.begin()));
    }
}

void SaveFlow::resumeExit(const Tape &t) {
    exiting=true;
    exit.all=true;
    exit.asked=t.identity;
}

SaveFlow::Leave SaveFlow::leave(SDL_Window *window) {
    auto &state=manager.state;
    const auto found=std::find_if(state.tapes.begin(),state.tapes.end(),[](auto &item) { return item->unsaved(); });
    if (found==state.tapes.end()) return Leave::Quit;
    auto &tape=**found;
    if (!exit.all) {
        // Seznam patří hlavnímu oknu, obnovíme ho i z lišty úloh.
        state.raise=state.focus=0;
        return Leave::Ask;
    }
    if (tape.editor.committing()) return Leave::Wait; // Panel Edit hodnoty použije při nejbližším vykreslení.
    auto &tried=tape.pending() ? exit.applied : exit.asked;
    if (tried==tape.identity) {
        exiting=false; // Hodnoty použít nešlo, výběr jména uživatel zrušil nebo zápis selhal.
        return Leave::Wait;
    }
    tried=tape.identity;
    manager.activate(size_t(found-state.tapes.begin()));
    if (tape.pending()) tape.applyDraft(Tape::Deferred::None);
    else if (!saveOriginal(tape)) save_revision(window,tape);
    return Leave::Wait;
}
