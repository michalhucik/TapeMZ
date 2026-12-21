/**
 * @file tape_manager.cpp
 * @brief Okna, otevřené pásky a příjem souborů TapeMZ!.
 */
#include "tape_manager.hpp"
#include "save_target.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <libintl.h>
#define _(text) gettext(text)

TapeManager::TapeManager(Preferences &preferences,Feedback &messages,SDL_WindowID window)
    : prefs(preferences), feedback(messages) {
    state.panes.emplace(0,window);
    state.slots.emplace(0,0);
}

size_t TapeManager::indexFor(uint64_t host) const {
    size_t found=state.tapes.size();
    for (size_t i=0;i<state.tapes.size();++i) if (state.tapes[i]->host==host) {
        found=i;
        if (host || state.tapes[i]->identity==state.primary) break;
    }
    return found;
}

uint64_t TapeManager::newPane() {
    unsigned slot=1;
    while (std::any_of(state.slots.begin(),state.slots.end(),[&](const auto &pair){return pair.second==slot;})) ++slot;
    state.panes.emplace(++serial,0);
    state.slots.emplace(serial,slot);
    return state.raise=state.focus=serial;
}

uint64_t TapeManager::destination(uint64_t host) {
    if (host==UINT64_MAX) return newPane();
    if (!state.panes.count(host)) host=0;
    return (host || prefs.newWindow) && indexFor(host)<state.tapes.size() ? newPane() : host;
}

void TapeManager::activate(size_t index) {
    if (state.active < state.tapes.size() && state.active != index) {
        state.tapes[state.active]->tools.autoplay = false;
        state.tapes[state.active]->tools.deck.pause();
    }
    state.active = index;
    if (state.focus!=state.tapes[index]->host) state.raise=state.tapes[index]->host;
    state.focus=state.tapes[index]->host;
    if (!state.focus) state.primary=state.tapes[index]->identity;
}

void TapeManager::locate(Tape &t,const Batch::Location &location) {
    if (location.report) {
        t.show(Report);
        for (unsigned i=0;i<t.doc->count;++i) if (t.doc->entries[i].status!=TAPE_OK) {
            t.select(i,false);
            break;
        }
        return;
    }
    if (location.digest.empty()) return;
    if (t.dirty() || t.diskHash!=location.digest || location.index>=t.doc->count) {
        fail(t.host,Operation::Open,_("The tape differs from the collection. Rebuild the index before selecting an entry."),t.path);
        return;
    }
    t.filter[0]=0;
    t.show(Records);
    t.select(location.index,false);
}

void TapeManager::discardQueued(uint64_t host) {
    state.requests.erase(std::remove_if(state.requests.begin(),state.requests.end(),
                   [host](const OpenRequest &entry){ return entry.host==host; }),state.requests.end());
}

void TapeManager::retirePane(uint64_t host) {
    discardQueued(host);
    if (!reader.owner && state.readerHost==host) {
        if (reader.busy()) reader.cancel=true;
        else { reader.choose=false; reader.archive.reset(); }
    }
    state.panes.erase(host);
    state.slots.erase(host);
    state.leaving.erase(host);
    feedback.retire(host);
    if (state.raise==host) state.raise=UINT64_MAX;
    if (state.focus==host) state.focus=0;
}

bool TapeManager::closeDue(uint64_t host,bool pressed,bool held) {
    if (pressed) state.leaving.insert(host);
    return !held && state.leaving.erase(host);
}

void TapeManager::open(const std::string &path,uint64_t host,bool follow,std::string previous) {
    if (host!=UINT64_MAX && !state.panes.count(host)) return;
    state.requests.push_back({Preferences::absolutePath(path),host,{},follow,std::move(previous)});
}

void TapeManager::receive(const std::string &path) {
    uint64_t host=UINT64_MAX;
    if (state.panes.count(state.focus) && indexFor(state.focus)==state.tapes.size()) host=state.focus;
    else for (const auto &pane:state.panes) if (indexFor(pane.first)==state.tapes.size()) {
        host=pane.first;
        break;
    }
    const auto ext=path.find_last_of('.');
    if (!path.empty() && ext!=std::string::npos && !SDL_strcasecmp(path.c_str()+ext,".tmzsession")) host=state.focus;
    // Nové okno pro soubor vznikne až po přečtení (destination()), po chybě čtení tak nezůstane prázdné.
    if (host!=UINT64_MAX) state.raise=state.focus=host;
    else if (path.empty()) newPane();
    if (!path.empty()) open(path,host,true);
}

void TapeManager::start(const std::string &path,bool follow,Batch::Location location) {
    auto suffix = path.find_last_of('.');
    if (suffix != std::string::npos && !SDL_strcasecmp(path.c_str()+suffix,".tmzsession")) {
        const auto target=follow || state.readerHost==UINT64_MAX ? state.active : indexFor(state.readerHost);
        if (target<state.tapes.size() && state.tapes[target]->tools.future.valid() &&
            (state.tapes[target]->tools.pending.target == tape::Target::Import ||
             (state.tapes[target]->doc->format == TAPE_WAV && state.tapes[target]->tools.pending.target == tape::Target::Audio))) {
            if (state.tapes[target]->sessionPath.empty()) state.tapes[target]->sessionPath = path;
            else fail(state.readerHost,Operation::Session,_("A session is already waiting for this recording."),path);
        } else fail(state.readerHost,Operation::Session,
                    session(path,state.readerHost,target<state.tapes.size() ? state.tapes[target].get() : nullptr),path);
        return;
    }
    for (size_t i = 0; i < state.tapes.size(); ++i) {
        const auto &current=state.tapes[i]->path;
        if (current==path || saving::sameFile(current,path)) {
            prefs.rememberLocated(path,readerPrevious);
            activate(i);
            state.raise=state.focus;
            locate(*state.tapes[i],location);
            return;
        }
    }
    if (!reader.start(path)) fail(state.readerHost,Operation::Open,reader.error,path);
    else readerLocation=std::move(location);
}

void TapeManager::pump(bool wait) {
    do {
        if (reader.poll(wait)) {
            Batch::Location location;
            std::swap(readerLocation,location);
            // Nové načtení patří oknu pásky, které se mezitím mohlo změnit.
            auto origin=state.readerHost;
            for (auto &item:state.tapes) if (reader.owner && item->identity==reader.owner) origin=item->host;
            const auto operation=reader.owner ? Operation::Reload : Operation::Open;
            std::string problem;
            if (reader.cancel) {
                reader.choose=false;
                reader.index.reset();
                tape::Bytes{}.swap(reader.bytes);
            } else fail(origin,operation,reader.error,reader.path);
            if (reader.owner) {
                if (reader.choose && !reader.cancel)
                    fail(origin,operation,_("The file is no longer a tape of the same format. Open it separately to inspect it."),reader.path);
                reader.choose=false;
                if (reader.success && !reader.cancel && reader.error.empty()) {
                    for (auto &item:state.tapes) if (item->identity==reader.owner) {
                        if (auto next=reloaded(*item,reader,problem)) {
                            if (state.primary==item->identity) state.primary=next->identity;
                            for (auto &peer:state.tapes) if (peer->other==item->identity) {
                                peer->other=next->identity;
                                peer->compared=0;
                            }
                            item=std::move(next);
                            feedback.ok(origin,operation);
                        } else fail(origin,operation,problem,reader.path);
                        break;
                    }
                }
                reader.owner=reader.version=0;
                reader.index.reset();
                tape::Bytes{}.swap(reader.bytes);
            } else if (reader.success && !reader.cancel) {
                auto t=std::make_unique<Tape>();
                t->path=reader.path;
                t->diskHash=reader.digest;
                if (!reader.member.empty()) {
                    t->saved=0;
                    t->diskHash.clear();
                    t->path=reader.path+"!/"+reader.member;
                    t->notices.push_back(_("Opened a working copy. The ZIP archive will not be modified."));
                }
                if (reader.range.frames) {
                    auto &w=reader.range;
                    t->saved=0;
                    t->path=std::string(_("Excerpt"))+" "+std::to_string(w.first)+"-"+std::to_string(w.last)+".wav";
                    t->notices.push_back(std::string(_("Source frames"))+" ["+std::to_string(w.first)+", "+
                                         std::to_string(w.last)+")  "+reader.path);
                }
                t->bytes.swap(reader.bytes);
                t->doc.swap(reader.index);
                t->jp=prefs.japanese;
                t->nameStyle=prefs.style;
                t->showInspector=prefs.inspector;
                if (auto next=indexed(std::move(t),problem)) {
                    if (!reader.member.empty() && next->doc->format!=TAPE_WAV && next->doc->format!=TAPE_RAW)
                        next->bindSource(next->path,reader.digest);
                    prefs.rememberLocated(reader.path,readerPrevious);
                    locate(*next,location);
                    next->host=destination(state.readerHost);
                    feedback.ok(next->host,operation);
                    state.tapes.push_back(std::move(next));
                    activate(state.tapes.size()-1);
                } else fail(origin,operation,problem,reader.path);
            }
        }
        if ((held && held()) || (!reader.busy() && reader.choose)) break;
        if (!reader.busy() && !state.requests.empty()) {
            auto path=std::move(state.requests.front());
            state.requests.pop_front();
            state.readerHost=path.host;
            readerPrevious=std::move(path.previous);
            start(path.path,path.follow,std::move(path.location));
        }
    } while (wait && (reader.busy() || !state.requests.empty()));
}

void TapeManager::close(size_t index) {
    auto host=state.tapes[index]->host;
    if (reader.owner==state.tapes[index]->identity && reader.busy()) reader.cancel=true;
    if (host) retirePane(host);
    state.tapes.erase(state.tapes.begin()+index);
    if (state.active && (index < state.active || state.active == state.tapes.size())) --state.active;
}

void TapeManager::create(tape::Bytes bytes,const char *suffix,const std::vector<tape::Slice> &origins) {
    static unsigned number = 0;
    auto item = std::make_unique<Tape>();
    item->bytes.swap(bytes);
    item->path = std::string(_("Untitled"))+" "+std::to_string(++number)+suffix;
    item->saved = 0;
    std::string problem;
    if (auto next = indexed(std::move(item),problem)) {
        if (!origins.empty() && !next->bindOrigins(origins)) {
            fail(state.focus,Operation::Create,_("Invalid source ranges for the inserted records."),{});
            return;
        }
        next->host=destination(state.focus);
        feedback.ok(next->host,Operation::Create);
        next->jp=prefs.japanese;
        next->nameStyle=prefs.style;
        next->showInspector=prefs.inspector;
        next->show(next->doc->format == TAPE_WAV ? Signal : next->doc->count ? Records : Edit);
        state.tapes.push_back(std::move(next));
        activate(state.tapes.size()-1);
    }
}
