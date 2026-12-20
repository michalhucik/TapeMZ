/**
 * @file test_tape_emulator.cpp
 * @brief Volitelná kontrola vložení testovací pásky přes JSONL, bez PLAY a BOOT.
 */
#include "tapemz/emulator.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <filesystem>
#include <fstream>
#include <cstdio>

/**
 * @brief Ověří odpověď skutečného emulátoru na vložení referenčního programu.
 * @param argc Čtyři argumenty včetně názvu nástroje.
 * @param argv Cesty v UTF-8 k emulátoru, referenční TMZ s V2TEST a adresáři pro kopie.
 * @return Nula při shodě názvu, adres a profilu. Při chybě jedna a popis.
 * @post V pracovním adresáři zůstanou předané kopie a diagnostika emulátoru.
 */
int main(int argc,char **argv) {
    namespace fs = std::filesystem;
    if (argc != 4 || !SDL_Init(0)) return 1;
    std::ifstream input(fs::u8path(argv[2]),std::ios::binary);
    tape::Bytes data(std::istreambuf_iterator<char>(input),{});
    if (data.empty()) { SDL_Quit(); return 1; }
    const std::atomic<bool> cancel{false};
    auto r = emulate(fs::absolute(fs::u8path(argv[1])).u8string(),fs::absolute(fs::u8path(argv[3])).u8string(),
                     data,TAPE_TMZ,false,cancel);
    SDL_Quit();
    if (!r.error.empty()) std::fprintf(stderr,"%s\n",r.error.c_str());
    for (auto &row : r.rows) std::printf("%s: %s\n",r.machine.c_str(),row.c_str());
    return !r.error.empty() || r.count != 1 || r.rows.size() != 1 ||
           r.rows.front().find("V2TEST") == std::string::npos ||
           r.rows.front().find("ROM-800-NOMINAL") == std::string::npos ||
           r.rows.front().find("1200h   1200h") == std::string::npos;
}
