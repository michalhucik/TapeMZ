/** @file worker.hpp
 * @brief Pracovní vlákna C++ s úklidem lokálních dat SDL. */
#pragma once
#include <SDL3/SDL_thread.h>
#include <future>
#include <functional>
#include <utility>

/**
 * @brief Spustí jednu úlohu mimo GUI a před zánikem vlákna uvolní data SDL.
 * @param fn Volatelný objekt přesunutý nebo zkopírovaný do pracovního vlákna.
 * @param args Argumenty předané hodnotou jako u std::async.
 * @pre Odkazované objekty i SDL musí přežít dokončení úlohy.
 * @return Budoucí výsledek nebo výjimka úlohy. Výsledek nesmí odkazovat na TLS.
 * @throws std::system_error Nelze vytvořit vlákno.
 * @throws std::bad_alloc Nedostatek paměti na uložení úlohy.
 */
template<class F,class... Args>
auto launchWorker(F &&fn,Args &&...args) {
    return std::async(std::launch::async,[](auto &&call,auto &&...values) -> decltype(auto) {
        /** @brief Lokální strážce ukončuje používání SDL v tomto vlákně i při výjimce. */
        struct Cleanup {
            /** @brief Uvolní data aktuálního vlákna bez možnosti ohlášení chyby. */
            ~Cleanup() { SDL_CleanupTLS(); }
        } cleanup;
        return std::invoke(std::forward<decltype(call)>(call),std::forward<decltype(values)>(values)...);
    },std::forward<F>(fn),std::forward<Args>(args)...);
}
