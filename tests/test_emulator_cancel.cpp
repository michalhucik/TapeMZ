/**
 * @file test_emulator_cancel.cpp
 * @brief Zavření pásky během kontroly v emulátoru, který neodpovídá. Emulátor zastupuje tentýž program.
 */
#include "tapemz/emulator.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs=std::filesystem;

/** @brief Zastoupí emulátor: 40 s neodpovídá a každých 20 ms prodlouží soubor beat v pracovní složce.
 * @param folder Pracovní složka z --work-dir. @return Vždy 0. */
static int silent(const char *folder) {
    for (int i=0;i<2000;++i) {
        std::ofstream(fs::u8path(folder)/"beat",std::ios::app) << '.';
        SDL_Delay(20);
    }
    return 0;
}

/** @brief Najde soubor beat zastupujícího procesu. @param dir Složka relací. @return Délka, nula před spuštěním. */
static uintmax_t beats(const fs::path &dir) {
    std::error_code ignored;
    for (fs::directory_iterator it(dir,ignored),end;it!=end;it.increment(ignored)) {
        const auto size=fs::file_size(it->path()/"beat",ignored);
        if (!ignored) return size;
    }
    return 0;
}

/** @brief Spustí kontrolu, zruší panel a změří, jak dlouho to blokovalo.
 * @param argc Počet argumentů. @param argv S --work-dir jde o zástupce emulátoru. @return 0 při shodě, jinak 1. */
int main(int argc,char **argv) {
    for (int i=1;i+1<argc;++i) if (!std::strcmp(argv[i],"--work-dir")) return silent(argv[i+1]);
#ifndef TAPEMZ_RAPIDJSON
    (void)silent; (void)beats;
    std::puts("Emulator cancel: SKIP, built without RapidJSON");
    return 0;
#else
    if (!SDL_Init(0)) return 1;
    tape::Bytes data(132,0);
    data[0]=1;
    std::memset(&data[1],0x0d,17);
    data[1]='A';
    data[0x12]=4;
    tape::Revision source;
    source.bytes=data;
    source.doc.reset(tape_document_open(source.bytes.data(),(uint32_t)source.bytes.size(),TAPE_MZF));
    const auto dir=fs::temp_directory_path()/("tapemz-emulator-"+std::to_string(SDL_GetPerformanceCounter()));
    Uint64 blocked=0;
    bool started=false;
    {
        Emulator emulator;
        emulator.start(source,fs::absolute(fs::u8path(argv[0])).u8string(),dir.u8string(),false);
        for (int i=0;i<500 && !(started=beats(dir)>0);++i) SDL_Delay(20);
        blocked=SDL_GetTicks();
    }
    blocked=SDL_GetTicks()-blocked;
    SDL_Delay(200);
    const auto before=beats(dir);
    SDL_Delay(300);
    const bool stopped=started && beats(dir)==before;
    std::error_code ignored;
    fs::remove_all(dir,ignored);
    SDL_Quit();
    if (!started || !stopped || blocked>2000) {
        std::fprintf(stderr,"Emulator cancel failed: started %d, stopped %d, blocked %u ms\n",started,stopped,unsigned(blocked));
        return 1;
    }
    std::puts("Emulator cancel: closing the tape stops the silent emulator");
    return 0;
#endif
}
