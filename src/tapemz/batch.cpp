/**
 * @file batch.cpp
 * @brief Příprava dávky se záznamem formátu, profilu a kolizí a zápis výsledků i přehledu CSV.
 * Náhled rezervuje přenositelné názvy bez rozlišení velikosti písmen UTF-8.
 * Zakázaný základ názvu dostane předponu podtržítka. Přidaná předpona
 * i pořadové číslo se v položce označí jako přejmenování.
 */
#include "batch.hpp"
#include "libs/tmz/tmz_mzt.h"
#include "libs/tape_ops/session.hpp"
#include "export.hpp"
#include "transfer.hpp"
#include "libs/tape_ops/codec.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <locale>
#include <cstring>
#include <stdexcept>
#include <libintl.h>
#ifdef _WIN32
#ifndef NOMINMAX
/** @brief Zamezí nahrazení funkcí std::min a std::max makry Win32 v tomto souboru. */
#define NOMINMAX
#endif
#include <windows.h>
#endif

/** @brief Vyhledá překlad jednou vyhodnoceného argumentu. */
#define _(s) gettext(s)
namespace fs = std::filesystem;
using tape::Target;
namespace {

/**
 * @brief Vytvoří binární dočasný soubor s automatickým odstraněním po uzavření.
 * Jméno je jedinečné i mezi současně běžícími instancemi, lze volat z více vláken.
 * @return Vlastněný proud pro fclose nebo NULL při chybě.
 * @throws std::filesystem::filesystem_error Nedostupný dočasný adresář.
 */
FILE *temporary() {
#ifdef _WIN32
    // Samotný čas nestačí: instance probuzené stejným tikem časovače dostanou stejnou hodnotu.
    static std::atomic<unsigned> serial{0};
    auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    auto file = fs::temp_directory_path()/("tapemz-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(++serial)+
                                           "-"+std::to_string(id)+".tmp");
    return _wfopen(file.c_str(),L"w+bxD");
#else
    return std::tmpfile();
#endif
}

/**
 * @brief Nastaví pozici v pracovním souboru i za hranicí 2 GiB.
 * @param f Platný binární proud bez souběžného přístupu.
 * @param offset Požadovaná pozice v rozsahu INT64_MAX.
 * @return true při úspěchu, jinak false bez dalšího čtení.
 */
bool position(FILE *f,uint64_t offset) {
#ifdef _WIN32
    return _fseeki64(f,(int64_t)offset,SEEK_SET) == 0;
#else
    return fseeko(f,(off_t)offset,SEEK_SET) == 0;
#endif
}

/**
 * @brief Určí výstupní příponu podle převodu.
 * @param o Volby celé pásky kromě rozdělení na MZF.
 * @return Statická přípona nebo NULL pro nepodporovaný cíl.
 */
const char *suffix(const tape::Options &o) {
    switch (o.target) {
        case Target::Tmz: case Target::Decode: return ".tmz";
        case Target::Tzx: return ".tzx";
        case Target::Tap: return ".tap";
        case Target::Mzt: case Target::UniCmt: return ".mzt";
        case Target::Wav:
            switch (o.container) {
                case tape::Container::Flac: return ".flac";
                case tape::Container::Aiff: return ".aiff";
                case tape::Container::Au: return ".au";
                default: return ".wav";
            }
        default: return nullptr;
    }
}

/**
 * @brief Rozvine šablonu jména pouze v jedné úrovni cílového adresáře.
 * @param pattern Text UTF-8 bez oddělovačů cesty a zvláštních znaků souborového systému.
 * @param path Původní cesta, použije se jen základ názvu.
 * @param index Pořadí zdroje od jedné.
 * @param side Výslovně přiřazená strana A nebo B. Znak - je přípustný jen bez {side}.
 * @return Jméno bez přípony a bez adresáře.
 * @throws std::runtime_error Neplatná šablona, prázdné nebo zakázané jméno.
 */
std::string expand(const char *pattern,const fs::path &path,unsigned index,char side) {
    std::string result;
    for (auto p=pattern; *p;) {
        if (!std::strncmp(p,"{stem}",6)) { result += path.stem().u8string(); p += 6; }
        else if (!std::strncmp(p,"{index}",7)) { result += std::to_string(index); p += 7; }
        else if (!std::strncmp(p,"{side}",6)) {
            if (side!='A' && side!='B') throw std::runtime_error(_("Choose side A or B for {side}."));
            result+=side;
            p+=6;
        }
        else if (*p == '{' || *p == '}') throw std::runtime_error(_("Unknown filename placeholder."));
        else result += *p++;
    }
    if (result.empty() || result == "." || result == ".." ||
        result.find_first_of("<>:\"/\\|?*") != std::string::npos ||
        std::any_of(result.begin(),result.end(),[](unsigned char c) { return c < 32; }))
        throw std::runtime_error(_("Invalid output name. Use {stem}, {side} or {index}, without a path."));
    return result;
}

/**
 * @brief Porovná obsah běžného výstupního souboru bez přepisování.
 * @param path Kandidát v cílové složce, symbolické odkazy se nepřijímají.
 * @param bytes Připravená data platná po dobu porovnání.
 * @param progress Sdílený příznak zrušení.
 * @return true při úplné shodě, jinak false včetně chyby čtení a přerušení.
 * @throws std::filesystem::filesystem_error Chyba dotazu na metadata.
 */
bool identical(const fs::path &path,const tape::Bytes &bytes,tape::Progress &progress) {
    if (!fs::is_regular_file(fs::symlink_status(path)) || fs::file_size(path)!=bytes.size()) return false;
    std::ifstream in(path,std::ios::binary);
    char buf[32768];
    for (size_t pos=0; pos<bytes.size();) {
        auto n=std::min(bytes.size()-pos,sizeof buf);
        if (progress.cancel || !in.read(buf,n) || std::memcmp(buf,bytes.data()+pos,n)) return false;
        pos+=n;
    }
    return in.peek()==std::char_traits<char>::eof() && !in.bad();
}

/**
 * @brief Načte jeden omezený soubor a případně rozbalí zvuk jako v hlavním okně.
 * @param path Cesta k existujícímu zdroji.
 * @param r Prázdný dokument, po úspěchu vlastní zdroj i index.
 * @param progress Sdílený příznak zrušení.
 * @param warning Přijme upozornění na ztrátový vstup.
 * @throws std::runtime_error Při chybě čtení, indexování či dekódování.
 */
void loadSource(const fs::path &path,tape::Revision &r,tape::Progress &progress,std::string &warning) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    auto n = (std::streamoff)in.tellg();
    if (n <= 0 || n > 128*1024*1024) throw std::runtime_error(_("Expected a readable file up to 128 MiB."));
    r.bytes.resize((size_t)n);
    in.seekg(0);
    for (size_t pos=0;pos<r.bytes.size();) {
        if (progress.cancel) throw std::runtime_error(_("Cancelled."));
        const auto count=std::min<size_t>(262144,r.bytes.size()-pos);
        if (!in.read((char *)r.bytes.data()+pos,count)) throw std::runtime_error(_("Incomplete input file."));
        pos+=count;
    }
    auto ext = path.extension().u8string();
    for (auto &c : ext) if (c >= 'A' && c <= 'Z') c += 32;
    auto hint = ext == ".tap" ? TAPE_TAP : ext == ".mzt" || ext == ".mzf" || ext == ".m12" ? TAPE_MZF : TAPE_RAW;
    if (hint == TAPE_RAW && tape::audio_candidate(r.bytes,ext)) {
        auto wave = tape::transcode(r.bytes,tape::Container::Wave,progress);
        if (!wave.error.empty()) throw std::runtime_error(wave.error);
        r.bytes.swap(wave.data);
        for (auto &w : wave.warnings) warning += w+" ";
    }
    auto stop=[](void *context,uint32_t)->int {
        return static_cast<tape::Progress *>(context)->cancel ? 1 : 0;
    };
    r.doc.reset(tape_document_scan(r.bytes.data(),(uint32_t)r.bytes.size(),hint,stop,&progress));
    if (progress.cancel) throw std::runtime_error(_("Cancelled."));
    if (!r.doc || r.doc->format == TAPE_RAW) throw std::runtime_error(_("Cannot recognize this tape."));
}
} // namespace

Batch::Batch(const TapeDocument &doc,const std::string &name,const std::vector<unsigned> &rows) : paths{name} {
    if (rows.empty() || rows.size()>doc.count) throw std::invalid_argument(_("No complete MZF programs."));
    programs.reserve(rows.size());
    for (unsigned i:rows) {
        if (i>=doc.count || (!programs.empty() && i<=programs.back().first))
            throw std::invalid_argument(_("No complete MZF programs."));
        const auto *entry=&doc.entries[i];
        tape::Bytes bytes(tape_entry_mzf(entry,nullptr,0));
        if (!bytes.empty()) tape_entry_mzf(entry,bytes.data(),(uint32_t)bytes.size());
        programs.emplace_back(i,std::move(bytes));
    }
    setFormat(6);
}

Batch::~Batch() {
    progress.cancel = true;
    if (job.valid()) job.wait();
}

void Batch::scanCollection() {
    collection={};
    visible.clear();
    error.clear();
    listSaved=false;
    search[0]=0;
    matchMode=0;
    try {
        tape::Collection next;
        for (const auto &source:paths) {
            if (progress.cancel) throw std::runtime_error(_("Cancelled."));
            tape::Revision input;
            std::string failure,warning;
            auto path=fs::u8path(source);
            try {
                loadSource(path,input,progress,warning);
            } catch (const std::runtime_error &e) {
                failure=e.what();
            }
            next.add(path.filename().u8string(),failure.empty() ? &input : nullptr,failure,japanese,progress.cancel);
            ++done;
        }
        next.count(progress.cancel);
        collection=std::move(next);
        filterCollection("",0);
    } catch (const std::exception &e) {
        collection={};
        visible.clear();
        error=e.what();
    }
}

void Batch::filterCollection(const char *query,int mode) {
    visible.clear();
    const bool program=!SDL_strncasecmp(query,"mzf:",4);
    const bool body=!SDL_strncasecmp(query,"body:",5);
    for (unsigned i=0;i<collection.rows.size();++i) {
        const auto &r=collection.rows[i];
        const auto &f=collection.files[r.file];
        if ((mode==1 && r.copies<2) || (mode==2 && r.bodies<2) ||
            (mode==3 && f.error.empty() && r.status==TAPE_OK)) continue;
        if (program) {
            if (r.program.empty() || !SDL_strcasestr(r.program.c_str(),query+4)) continue;
        } else if (body) {
            if (r.body.empty() || !SDL_strcasestr(r.body.c_str(),query+5)) continue;
        } else if (*query && !SDL_strcasestr(r.name.c_str(),query) && !SDL_strcasestr(f.name.c_str(),query) &&
            !SDL_strcasestr(f.format.c_str(),query) && !SDL_strcasestr(r.program.c_str(),query) &&
            !SDL_strcasestr(r.body.c_str(),query)) continue;
        visible.push_back(i);
    }
}

void Batch::addDirectory(const std::string &root,bool recursive) {
    error.clear();
    done=0;
    try {
        constexpr size_t maxInputs=262144,maxBytes=64u*1024*1024;
        std::vector<std::string> files;
        std::vector<fs::path> pending{fs::absolute(fs::u8path(root))};
        size_t bytes=0;
        auto check=[&] {
            if (progress.cancel) throw std::runtime_error(_("Cancelled."));
        };
        auto account=[&](size_t size) {
            if (size>maxBytes-bytes) throw std::runtime_error(_("Too many input paths or folder names."));
            bytes+=size;
        };
        check();
        while (!pending.empty()) {
            auto dir=std::move(pending.back());
            pending.pop_back();
            check();
            for (const auto &entry:fs::directory_iterator(dir)) {
                check();
#ifdef _WIN32
                const auto attributes=GetFileAttributesW(entry.path().c_str());
                if (attributes==INVALID_FILE_ATTRIBUTES) throw std::runtime_error(_("Cannot open folder."));
                if (attributes&FILE_ATTRIBUTE_REPARSE_POINT) continue;
#endif
                const auto status=entry.symlink_status();
                if (fs::is_directory(status) && recursive) {
                    account(entry.path().u8string().size());
                    pending.push_back(entry.path());
                }
                if (!fs::is_regular_file(status)) continue;
                auto ext=entry.path().extension().u8string();
                for (auto &c:ext) if (c>='A' && c<='Z') c+='a'-'A';
                if (ext!=".mzf" && ext!=".m12" && ext!=".mzt" && ext!=".tmz" &&
                    ext!=".tap" && ext!=".tzx" && ext!=".wav" &&
                    !(tape::codecs() && tape::audio_candidate({},ext))) continue;
                if (paths.size()+files.size()>=maxInputs)
                    throw std::runtime_error(_("Too many input paths or folder names."));
                auto path=entry.path().u8string();
                account(path.size());
                if (!tape::singleLine(path,32768)) throw std::runtime_error(_("Invalid path or plan too large."));
                files.push_back(std::move(path));
                ++done;
            }
        }
        check();
        if (files.empty()) throw std::runtime_error(_("No matching tapes."));
        std::sort(files.begin(),files.end());
        check();
        paths.reserve(paths.size()+files.size());
        for (auto &path:files) paths.push_back(std::move(path));
    } catch (const fs::filesystem_error &) {
        error=_("Cannot open folder.");
    } catch (const std::exception &e) {
        error=e.what();
    }
}

char Batch::side(size_t index) const {
    return index<paths.size() && index<sides.size() ? sides[index] : '-';
}

void Batch::swapInputs(size_t a,size_t b) {
    if (a>=paths.size() || b>=paths.size() || a==b) return;
    if (a<sides.size() || b<sides.size()) {
        sides.resize(paths.size(),'-');
        std::swap(sides[a],sides[b]);
    }
    paths[a].swap(paths[b]);
}

void Batch::eraseInput(size_t index) {
    if (index>=paths.size()) return;
    paths.erase(paths.begin()+index);
    if (index<sides.size()) sides.erase(sides.begin()+index);
}

void Batch::retryFailedInputs() {
    std::vector<std::string> files;
    std::vector<char> marks;
    for (const auto &item:items) if (!item.size && !item.error.empty()) {
        files.push_back(item.source);
        marks.push_back(side(item.input));
    }
    paths.swap(files);
    sides.swap(marks);
    items.clear();
    spool.reset();
    accepted=false;
}

void Batch::prepare() {
    error.clear();
    items.clear();
    spool.reset();
    auto previous=std::move(routes);
    routes.clear();
    try {
        auto dir = fs::u8path(folder);
        if (!fs::is_directory(dir)) throw std::runtime_error(_("Choose an output folder."));
        if (!extract && !suffix(options)) throw std::runtime_error(_("Unsupported batch target."));
        spool.reset(temporary());
        if (!spool) throw std::runtime_error(_("Cannot create a temporary batch file."));
        // Shodné pořadí při obnově plánu na Windows i na Linuxu.
        auto before=[](const std::string &a,const std::string &b) {
            return SDL_strcasecmp(a.c_str(),b.c_str())<0;
        };
        std::set<std::string,decltype(before)> reserved(before);
        uint64_t cursor = 0;
        unsigned index = 0;
        for (auto &source : paths) {
            if (progress.cancel) break;
            ++index;
            TapeFormat detected=programs.empty() ? TAPE_RAW : TAPE_MZF;
            std::string profile;
            try {
                auto path = fs::u8path(source);
                auto stem = expand(pattern,path,index,side(index-1));
                tape::Revision r;
                std::string warning;
                if (programs.empty()) {
                    loadSource(path,r,progress,warning);
                    detected=r.doc->format;
                }
                if (programs.empty() && normalizeEnd && r.doc->format == TAPE_MZF && r.doc->count == 1 &&
                    r.doc->entries[0].status == TAPE_END_ADDRESS) {
                    auto adjusted = tape::measuredProgram(r.doc->entries[0],true);
                    tape::Index index(tape_document_open(adjusted.data(),(uint32_t)adjusted.size(),TAPE_MZF),tape_document_free);
                    if (!index || index->count != 1 || index->entries[0].status != TAPE_OK)
                        throw std::runtime_error(_("Cannot verify the corrected MZF."));
                    r.doc.swap(index);
                    r.bytes.swap(adjusted);
                    warning += _("Possible end address replaced with the measured MZF length. ");
                }
                auto stage = [&](const tape::Bytes &bytes,const std::string &tail) {
                    if (bytes.empty()) throw std::runtime_error(_("No output data."));
                    if (items.size() >= 262144) throw std::runtime_error(_("Too many batch outputs."));
                    Item item;
                    item.source = source;
                    item.input=index-1;
                    item.detected=detected;
                    item.profile=profile;
                    item.warning = warning;
                    auto base=stem;
                    if (!tape::recordingName(base+tail)) {
                        base.insert(0,"_");
                        item.renamed=true;
                    }
                    item.name=base+tail;
                    for (unsigned number=2;; ++number) {
                        if (!tape::recordingName(item.name))
                            throw std::runtime_error(_("Invalid output name. Use {stem}, {side} or {index}, without a path."));
                        auto destination=dir/fs::u8path(item.name);
                        if (!reserved.count(item.name)) {
                            const auto state=fs::symlink_status(destination);
                            bool exists=fs::exists(state);
                            if (fs::is_regular_file(state) && resume && identical(destination,bytes,progress)) {
                                reserved.insert(item.name);
                                item.saved=true;
                                item.size=(unsigned)bytes.size();
                                item.warning+=_(" Existing output matches byte for byte.");
                                items.push_back(std::move(item));
                                return;
                            }
                            // Zbytek přerušeného zápisu může také patřit jiné živé instanci.
                            auto temporary=destination;
                            temporary+=".tapemz-part";
                            if (!exists && !fs::exists(fs::symlink_status(temporary))) {
                                reserved.insert(item.name);
                                break;
                            }
                        }
                        if (progress.cancel) return;
                        if (number > 10000) throw std::runtime_error(_("Too many name collisions."));
                        item.renamed=true;
                        item.name = base+"-"+std::to_string(number)+tail;
                    }
                    item.offset = cursor;
                    item.size = (unsigned)bytes.size();
                    if (!position(spool.get(),cursor) || std::fwrite(bytes.data(),1,bytes.size(),spool.get()) != bytes.size() ||
                        std::fflush(spool.get())) throw std::runtime_error(_("Temporary storage is full or unavailable."));
                    items.push_back(std::move(item));
                    cursor += bytes.size();
                };
                if (!programs.empty()) {
                    warning=_("Header and body only. Timing is omitted.");
                    for (const auto &row:programs) {
                        if (progress.cancel) break;
                        auto number=std::to_string(row.first+1);
                        if (row.second.empty())
                            items.push_back({source+" #"+number,{},{},_("No complete MZF programs."),0,0,false,0,detected});
                        else stage(row.second,"-"+number+".mzf");
                    }
                } else if (extract) {
                    unsigned count = 0;
                    for (unsigned i=0; i<r.doc->count; ++i)
                        if (tape_entry_mzf(&r.doc->entries[i],nullptr,0)) ++count;
                    if (!count) throw std::runtime_error(_("No complete MZF programs."));
                    warning += _("Header and body only. Timing is omitted.");
                    if (r.doc->count != count)
                        warning += " "+std::string(_("Skipped entries: "))+std::to_string(r.doc->count-count);
                    for (unsigned i=0; i<r.doc->count && !progress.cancel; ++i) {
                        auto &e = r.doc->entries[i];
                        tape::Bytes program(tape_entry_mzf(&e,nullptr,0));
                        if (program.empty()) continue;
                        tape_entry_mzf(&e,program.data(),(uint32_t)program.size());
                        stage(program,"-"+std::to_string(i+1)+".mzf");
                    }
                } else {
                    auto o = options;
                    if (o.target==Target::Wav && (r.doc->format==TAPE_TZX || r.doc->format==TAPE_TMZ)) {
                        Route *route=nullptr;
                        for (unsigned i=0; i<r.doc->count; ++i) {
                            auto &e=r.doc->entries[i];
                            if (e.id!=0x28) continue;
                            if (!route) {
                                auto hash=tape::fingerprint(r.bytes);
                                if (hash.empty()) throw std::runtime_error(_("Cannot identify Select source."));
                                route=&routes[hash];
                                route->source=source;
                                route->count=r.doc->count;
                                auto old=previous.find(hash);
                                if (old!=previous.end()) route->choices=old->second.choices;
                            }
                            auto menu=tape::branches(r.bytes.data()+e.offset,e.size);
                            if (menu.empty()) throw std::runtime_error(_("Invalid Select menu."));
                            route->menus[i]=std::move(menu);
                        }
                        if (route) {
                            o.choices=route->choices;
                            for (auto &menu : route->menus) {
                                auto choice=o.choices.find(menu.first);
                                if (choice==o.choices.end() || choice->second>=menu.second.size())
                                    throw std::runtime_error(_("Go back to inputs and choose the Select branches."));
                                warning+=std::string(_("Select index "))+std::to_string(menu.first)+" -> "+
                                    std::to_string((int)menu.first+menu.second[choice->second].offset)+". ";
                            }
                        }
                    }
                    if (o.profile.empty()) o.profile = r.doc->count == 1 ? "ROM-800-NOMINAL" : "UNICMT";
                    if (detected==TAPE_MZF && o.target!=Target::Decode) profile=o.profile;
                    auto converted = tape::convert(*r.doc,r.bytes,o,progress);
                    if (!converted.error.empty()) throw std::runtime_error(converted.error);
                    if (!converted.verificationError.empty())
                        throw std::runtime_error(std::string(_("Audio verification failed: "))+converted.verificationError);
                    if (converted.verified)
                        warning+=std::string(_("Verified programs: "))+std::to_string(converted.verified)+". ";
                    for (auto &w : converted.warnings) warning += w+" ";
                    if (!converted.omitted.empty())
                        warning += std::string(_("Skipped entries: "))+std::to_string(converted.omitted.size())+" ";
                    if (o.target == Target::Decode) {
                        for (auto &record : converted.findings)
                            if (record.damaged || record.copy2)
                                warning += std::string(_("Check data at frame "))+std::to_string(record.begin)+" ";
                        warning += _("Only detected records are saved.");
                    }
                    if (o.target == Target::Mzt || o.target == Target::UniCmt)
                        warning += _("Original timing and routing are not stored.");
                    if (o.target == Target::Tap) warning += _("Pauses and control flow are omitted.");
                    if (o.target == Target::Wav && r.doc->format != TAPE_WAV)
                        warning += _("Only the rendered signal is included.");
                    if (!progress.cancel) stage(converted.data,suffix(o));
                }
            } catch (const std::exception &e) {
                if (!progress.cancel) items.push_back({source,{},{},e.what(),0,0,false,index-1,detected,profile});
            }
            ++done;
        }
        if (progress.cancel) error = _("Preview stopped. Only completed items are shown.");
    } catch (const std::exception &e) {
        error = e.what();
    }
}

tape::Bytes Batch::resultsCsv() const {
    static const char *const formats[]={"RAW","MZF/MZT","ZX TAP","TMZ","TZX","WAV"};
    std::ostringstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.imbue(std::locale::classic());
    out<<"input,side,source,format,profile,output,bytes,renamed,state,warning,error\r\n";
    for (const auto &item:items) {
        if (progress.cancel) throw std::runtime_error(_("Cancelled."));
        out<<item.input+1<<',';
        if (side(item.input)!='-') out<<side(item.input);
        out<<',';
        tape::csvField(out,item.source.substr(item.source.find_last_of("/\\")+1));
        out<<','<<formats[item.detected]<<',';
        tape::csvField(out,item.profile);
        out<<',';
        tape::csvField(out,item.name);
        out<<','<<item.size<<','<<int(item.renamed)<<','
           <<(item.saved ? "saved" : item.error.empty() ? "pending" : item.size ? "write_error" : "input_error")<<',';
        tape::csvField(out,item.warning);
        out<<',';
        tape::csvField(out,item.error);
        out<<"\r\n";
        if (out.tellp()>64*1024*1024) throw std::runtime_error(_("The batch report exceeds 64 MiB."));
    }
    const auto text=out.str();
    return {text.begin(),text.end()};
}

void Batch::publish() {
    error.clear();
    for (auto &item : items) {
        if (progress.cancel) { error = _("Stopped. Completed files remain on disk."); break; }
        ++done;
        if (!item.size || item.saved) continue;
        item.error.clear();
        try {
            tape::Bytes data(item.size);
            if (!spool || !position(spool.get(),item.offset) ||
                std::fread(data.data(),1,data.size(),spool.get()) != data.size())
                throw std::runtime_error(_("Cannot read staged data."));
            auto path = fs::u8path(folder)/fs::u8path(item.name);
            WriteFailure failure;
            if (!save_new_file(path.u8string(),data,&progress.cancel,nullptr,&failure)) throw std::runtime_error(writeFailureText(failure));
            item.saved = true;
        } catch (const std::exception &e) {
            item.error = e.what();
        }
    }
}

void ProgramImport::capture(const TapeDocument &doc,unsigned before) {
    boundary=std::min(doc.count,before);
    origins.clear();
    pulses=TMZ_MZT_CMTSPEED_PULSES_1X;
    if (doc.format!=TAPE_MZF || !boundary) return;
    auto &last=doc.entries[boundary-1];
    if (last.status==TAPE_OK && (!last.speed || boundary>1))
        std::copy_n(last.pulses,4,pulses.begin());
}

tape::Result assemble(const std::vector<std::string> &paths,TapeFormat format,tape::Progress &progress,ProgramImport *put,
                      std::vector<tape::Slice> *combined) {
    auto origins=put ? &put->origins : combined;
    if (origins) origins->clear();
    tape::Result result;
    std::string source;
    try {
        bool mzt=format==TAPE_MZF;
        if (paths.empty() || (!mzt && format!=TAPE_TMZ)) throw std::runtime_error(_("Choose a tape format and source files."));
        std::vector<std::array<uint16_t,4>> speeds;
        unsigned entries=0;
        for (auto &path : paths) {
            source=path;
            if (progress.cancel) throw std::runtime_error(_("Cancelled."));
            tape::Revision input;
            std::string warning;
            loadSource(fs::u8path(path),input,progress,warning);
            auto &doc=*input.doc;
            if (put && doc.format!=TAPE_MZF)
                throw std::runtime_error(_("MZT assembly requires MZF, M12 or MZT files."));
            if (!doc.count || doc.format==TAPE_WAV)
                throw std::runtime_error(_("Use non-empty tape images. Decode recordings in Recovery first."));
            if (origins && !input.bindSource(path,tape::fingerprint(input.bytes)))
                throw std::runtime_error(_("Invalid source ranges for the inserted records."));
            tape::Bytes part;
            if (mzt) {
                if (doc.format!=TAPE_MZF) throw std::runtime_error(_("MZT assembly requires MZF, M12 or MZT files."));
                for (unsigned i=0; i<doc.count; ++i) {
                    auto &e=doc.entries[i];
                    if (origins) origins->push_back(input.origin(i));
                    if (e.status!=TAPE_OK || (e.speed && i+1==doc.count))
                        throw std::runtime_error(_("Incomplete program or trailing speed header."));
                    speeds.push_back({e.pulses[0],e.pulses[1],e.pulses[2],e.pulses[3]});
                }
                entries+=doc.count;
                part.swap(input.bytes);
            } else {
                tape::Options recipe{Target::Tmz};
                if (doc.format==TAPE_MZF && doc.count==1) recipe.profile="ROM-800-NOMINAL";
                auto converted=tape::convert(doc,input.bytes,recipe,progress);
                if (!converted.error.empty()) throw std::runtime_error(converted.error);
                for (auto &message : converted.warnings) result.warnings.push_back(path+": "+message);
                part.swap(converted.data);
                const auto count=tape::validatePart(part,TAPE_TMZ);
                if (origins) {
                    if (converted.blockSources.size()!=count)
                        throw std::runtime_error(_("Invalid source ranges for the inserted records."));
                    for (auto index:converted.blockSources) {
                        auto slice=input.origin(index);
                        if (!slice.valid()) throw std::runtime_error(_("Invalid source ranges for the inserted records."));
                        origins->push_back(std::move(slice));
                    }
                }
                entries+=count;
            }
            size_t skip=mzt || result.data.empty() ? 0 : 10;
            if (entries>262144 || result.data.size()+part.size()-skip>128u*1024*1024)
                throw std::runtime_error(_("Combined image exceeds 128 MiB or 262144 entries."));
            result.data.insert(result.data.end(),part.begin()+skip,part.end());
        }
        source.clear();
        tape::Index joined(tape_document_open(result.data.data(),(uint32_t)result.data.size(),format),tape_document_free);
        if (!joined || joined->format!=format || joined->count!=entries)
            throw std::runtime_error(_("Combined record boundaries changed."));
        auto inherited=put ? put->pulses : std::array<uint16_t,4>{};
        for (unsigned i=0; i<entries; ++i) {
            auto &e=joined->entries[i];
            if (put && mzt) {
                if (e.speed) {
                    if (i || put->boundary) std::copy_n(e.pulses,4,inherited.begin());
                }
                else if (inherited!=speeds[i])
                    throw std::runtime_error(_("Combining would change UniCMT timing. Use TMZ instead."));
            }
            if (e.status!=TAPE_OK) throw std::runtime_error(_("Invalid combined record."));
            if (mzt && !e.speed && !std::equal(speeds[i].begin(),speeds[i].end(),e.pulses))
                throw std::runtime_error(_("Combining would change UniCMT timing. Use TMZ instead."));
        }
        if (!mzt) result.warnings.push_back(_("Clock, signal level and playback state can carry across tape boundaries. Check the combined signal."));
    } catch (const std::exception &e) {
        result={};
        if (origins) origins->clear();
        result.error=(source.empty() ? "" : source+": ")+e.what();
    }
    return result;
}
