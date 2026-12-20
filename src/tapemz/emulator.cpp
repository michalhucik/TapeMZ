/**
 * @file emulator.cpp
 * @brief Izolované vložení pásky a dotaz na obsah přes standardní proudy.
 */
#include "controls.hpp"
#include "uikit/ui_widgets.h"
#include "worker.hpp"
#include "emulator.hpp"
#include "export.hpp"
#include "imgui.h"
#include <SDL3/SDL.h>
#include <libintl.h>
#include <filesystem>
#include <sstream>
#include <chrono>
#include <stdexcept>
#ifdef TAPEMZ_RAPIDJSON
#include <rapidjson/document.h>
#endif

/** @brief Přeloží text panelu, argument vyhodnocuje jednou. */
#define _(s) gettext(s)
namespace ui = ImGui;
namespace fs = std::filesystem;
namespace {
#ifdef TAPEMZ_RAPIDJSON
/**
 * @brief Přečte pozdrav a odpověď cmt_tape_list, neznámé události vynechá.
 * @param data Dokončený výpis JSONL omezený délkou.
 * @param result Výsledek bez vypůjčených odkazů do JSON.
 * @throws std::runtime_error Při chybě protokolu nebo odmítnutí média.
 */
void parse(const std::string &data,Emulation &result) {
    std::istringstream input(data);
    std::string line;
    while (std::getline(input,line)) {
        rapidjson::Document json;
        if (json.Parse(line.c_str()).HasParseError() || !json.IsObject()) continue;
        auto get = [](const auto &object,const char *key) -> std::string {
            return object.IsObject() && object.HasMember(key) && object[key].IsString() ? object[key].GetString() : "";
        };
        if (get(json,"type") == "hello" && json.HasMember("capabilities"))
            result.machine = get(json["capabilities"],"full_name");
        if (get(json,"type") != "response" || !json.HasMember("req_id") || !json["req_id"].IsInt() ||
            json["req_id"].GetInt() != 1) continue;
        if (!json.HasMember("success") || !json["success"].IsTrue() || !json.HasMember("data") ||
            !json["data"].IsObject()) break;
        auto &d = json["data"];
        if (!d.HasMember("available") || !d["available"].IsTrue() || !d.HasMember("count") ||
            !d["count"].IsUint() || !d.HasMember("blocks") || !d["blocks"].IsArray() || get(d,"path").empty())
            throw std::runtime_error(_("The emulator did not report an inserted tape."));
        std::error_code ec;
        if (!fs::equivalent(fs::u8path(get(d,"path")),fs::u8path(result.copy),ec))
            throw std::runtime_error(_("Emulator reported a different tape path."));
        result.count = d["count"].GetUint();
        result.truncated = d.HasMember("truncated") && d["truncated"].IsTrue();
        for (auto &item : d["blocks"].GetArray()) {
            if (!item.IsObject()) continue;
            std::ostringstream row;
            if (item.HasMember("block_id") && item["block_id"].IsUint()) row << item["block_id"].GetUint() << "   ";
            row << get(item,"name") << "   " << get(item,"status") << "   " << get(item,"profile");
            if (item.HasMember("size") && item["size"].IsUint()) row << "   " << item["size"].GetUint() << " B";
            for (auto field : {"load_addr","exec_addr"}) if (item.HasMember(field) && item[field].IsUint())
                row << "   " << std::uppercase << std::hex << item[field].GetUint() << "h";
            result.rows.push_back(row.str());
        }
        return;
    }
    throw std::runtime_error(_("No valid cassette response from this emulator version."));
}

/**
 * @brief Odešle jediný dotaz a uzavře vstup, což ukončí režim pipe.
 * @param process Vlastní ověřovací proces s oběma proudy typu APP.
 * @param cancel Příznak zrušení, čte se v každém kroku čekání.
 * @return Úplný výstup s mezí 16 MiB.
 * @throws std::runtime_error Chyba proudů, časového limitu nebo zrušení, proces ukončí volající.
 */
std::string inspect(SDL_Process *process,const std::atomic<bool> &cancel) {
    auto in = SDL_GetProcessInput(process);
    auto out = SDL_GetProcessOutput(process);
    const char request[] = "{\"req_id\":1,\"cmd\":\"cmt_tape_list\"}\n";
    if (!in || !out || SDL_WriteIO(in,request,sizeof request-1) != sizeof request-1 || !SDL_CloseIO(in))
        throw std::runtime_error(_("Cannot request the emulator tape list."));
    std::string response;
    const auto deadline = SDL_GetTicks()+30000;
    bool exited = false;
    int status = 0;
    while (SDL_GetTicks() < deadline) {
        if (cancel) throw std::runtime_error(_("Cancelled."));
        char buffer[8192];
        size_t size = SDL_ReadIO(out,buffer,sizeof buffer);
        if (size) {
            if (response.size()+size > 16u*1024*1024) throw std::runtime_error(_("Emulator response too large."));
            response.append(buffer,size);
        } else if (exited) {
            if (status != 0) throw std::runtime_error(_("Emulator could not open this tape."));
            return response;
        } else {
            exited = SDL_WaitProcess(process,false,&status);
            SDL_Delay(5);
        }
    }
    throw std::runtime_error(_("Emulator did not finish in 30 seconds."));
}
#endif

/**
 * @brief Přiřadí příponu podporovanému typu dokumentu.
 * @param format Zjištěný formát pásky.
 * @return Statická přípona včetně tečky, NULL pro neznámá data.
 */
const char *extension(TapeFormat format) {
    switch (format) {
        case TAPE_MZF: return ".mzt";
        case TAPE_TAP: return ".tap";
        case TAPE_TMZ: return ".tmz";
        case TAPE_TZX: return ".tzx";
        case TAPE_WAV: return ".wav";
        default: return nullptr;
    }
}
} // namespace

Emulation emulate(const std::string &exe,const std::string &directory,const tape::Bytes &bytes,
                  TapeFormat format,bool launch,const std::atomic<bool> &cancel) {
    Emulation result;
    try {
#ifndef TAPEMZ_RAPIDJSON
        (void)cancel;
        if (!launch) throw std::runtime_error(_("Emulator inspection requires RapidJSON."));
#endif
        auto app = fs::u8path(exe);
        auto dir = fs::u8path(directory);
        const char *suffix = extension(format);
        if (!suffix || !app.is_absolute() || !dir.is_absolute() || !fs::is_regular_file(app))
            throw std::runtime_error(_("Check the emulator folder and tape format."));
        fs::create_directories(dir);
        auto id = std::chrono::system_clock::now().time_since_epoch().count();
        auto session = dir/("session-"+std::to_string(id));
        if (!fs::create_directory(session)) throw std::runtime_error(_("Cannot create a separate session."));
        auto path = (session/(std::string("tape")+suffix)).u8string();
        if (!save_new_file(path,bytes)) throw std::runtime_error(_("Cannot save a working copy."));
        result.copy = path;
        std::string work = session.u8string();
        const char *args[]{exe.c_str(),"--no-version-check","--no-save-ini","--cfg-dir",work.c_str(),
                           "--work-dir",work.c_str(),"--cmt",path.c_str(),launch ? nullptr : "--mcp-pipe",
                           "--headless",nullptr};
        auto props = SDL_CreateProperties();
        bool ready = props && SDL_SetPointerProperty(props,SDL_PROP_PROCESS_CREATE_ARGS_POINTER,args) &&
            SDL_SetStringProperty(props,SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING,work.c_str()) &&
            SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDERR_NUMBER,SDL_PROCESS_STDIO_NULL) &&
            SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,launch ? SDL_PROCESS_STDIO_NULL : SDL_PROCESS_STDIO_APP) &&
            SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,launch ? SDL_PROCESS_STDIO_NULL : SDL_PROCESS_STDIO_APP);
        std::unique_ptr<SDL_Process,decltype(&SDL_DestroyProcess)> process(
            ready ? SDL_CreateProcessWithProperties(props) : nullptr,SDL_DestroyProcess);
        SDL_DestroyProperties(props);
        if (!process) throw std::runtime_error(SDL_GetError());
        result.launched = launch;
#ifdef TAPEMZ_RAPIDJSON
        if (!launch) {
            std::string data;
            try {
                data = inspect(process.get(),cancel);
            } catch (...) {
                SDL_KillProcess(process.get(),true);
                throw;
            }
            parse(data,result);
        }
#endif
    } catch (const std::exception &e) {
        result.error = e.what();
    }
    return result;
}

Emulator::~Emulator() {
    cancel = true;
    if (job.valid()) job.wait();
}

void Emulator::start(const tape::Revision &source,const std::string &exe,const std::string &directory,bool launch) {
    result = {};
    version = source.version;
    try {
        job = launchWorker(emulate,exe,directory,source.bytes,source.doc->format,launch,std::cref(cancel));
    } catch (const std::exception &e) { result.error = e.what(); }
}

void Emulator::draw(const tape::Revision &source,const std::string &profile) {
    const char *names[]{"MZ-800","MZ-700 PAL","MZ-700 NTSC","MZ-1500"};
    const char *apps[]{"mz800emu","mz700emu-pal","mz700emu-ntsc","mz1500emu"};
    if (!initialized) {
        initialized = true;
        auto base = fs::u8path(SDL_GetBasePath());
        auto dir = base/"emu";
        std::error_code ec;
        if (!fs::is_directory(dir,ec)) dir = base/".."/".."/"emu";
        SDL_strlcpy(folder,dir.lexically_normal().u8string().c_str(),sizeof folder);
    }
    if (job.valid()) {
        if (job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try { result = job.get(); }
            catch (const std::exception &e) { result.error = e.what(); }
        } else {
            ui::TextUnformatted(_("Waiting for the emulator..."));
            return;
        }
    }
    const controls::Form form("emulator",{_("Machine"),_("Emulator folder")});
    if (controls::choice(_("Machine"),&model,names,4)) { result = {}; version = 0; }
    if (controls::text(_("Emulator folder"),folder,sizeof folder)) { result = {}; version = 0; }
    auto app = fs::u8path(folder)/apps[model];
#ifdef _WIN32
    app += ".exe";
#endif
    controls::hint(app.u8string().c_str());
    controls::note(_("Use a trusted emulator. A separate tape copy is inserted in STOP, without booting or pressing Play. Session files remain on disk."));
    bool check = false;
    controls::commands();
#ifdef TAPEMZ_RAPIDJSON
    check = controls::action(_("Check import"));
    controls::beside(_("Open in emulator"));
#endif
    bool launch = controls::action(_("Open in emulator"),UI_BUTTON_PRIMARY);
    if (check || launch) {
        if (source.doc->format==TAPE_TZX)
            for (unsigned i=0;i<source.doc->count;++i)
                if (source.doc->entries[i].id>=0x40 && source.doc->entries[i].id<=0x4f) {
                    result={};
                    result.error=_("Reserved TZX blocks may be misread as MZ data by the emulator.");
                    return;
                }
        result = {};
        if (profile.empty()) result.error = _("Cannot create a separate session.");
        else start(source,app.u8string(),(fs::u8path(profile)/"emulator").u8string(),launch);
    }
    if (!result.copy.empty() || !result.error.empty()) controls::section(_("Result"));
    if (!result.copy.empty()) ui::TextWrapped("%s",result.copy.c_str());
    if (!result.error.empty()) controls::problem(result.error.c_str());
    else if (result.launched) ui::TextUnformatted(_("Emulator started."));
    else if (!result.copy.empty()) {
        ui::TextWrapped(_("%s: %u blocks. Import only, loading was not tested."),result.machine.c_str(),result.count);
        if (result.truncated) ui::TextUnformatted(_("Partial list returned by emulator."));
        for (auto &row : result.rows) ui::TextUnformatted(row.c_str());
    }
    if (version && version != source.version) ui::TextUnformatted(_("Result belongs to another revision."));
}
