/**
 * @file test_mac_menu.mm
 * @brief Cmd+W na macOS: nabídka SDL nesmí zavírat okno, klávesa musí programu zůstat.
 *
 * Test pošle aplikaci stejnou událost klávesnice jako systém, nejdřív s původní nabídkou SDL a pak po úpravě.
 * První průchod hlídá i to, že pokus zavření opravdu vyvolá, jinak by druhý nic nedokazoval.
 * Potřebuje přihlášenou plochu macOS.
 */
#include "../src/tapemz/mac_menu.hpp"
#include <SDL3/SDL.h>
#import <AppKit/AppKit.h>
#include <cstdio>

/** @brief Co program dostal po jednom stisku. */
struct Seen {
    int key=0;   /**< Stisky W s Cmd. */
    int close=0; /**< Žádosti o zavření okna nebo konec programu. */
};

/** @brief Zpracuje události SDL. @param ms Doba čekání v ms. @return Počty sledovaných událostí. */
static Seen pump(Uint64 ms) {
    Seen seen;
    const Uint64 end=SDL_GetTicks()+ms;
    while (SDL_GetTicks()<end) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type==SDL_EVENT_KEY_DOWN && event.key.scancode==SDL_SCANCODE_W && (event.key.mod&SDL_KMOD_GUI)) ++seen.key;
            if (event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED || event.type==SDL_EVENT_QUIT) ++seen.close;
        }
        SDL_Delay(5);
    }
    return seen;
}

/**
 * @brief Pošle aplikaci jednu událost klávesnice.
 * @param type Stisk, puštění nebo změna modifikátorů. @param flags Modifikátory po události.
 * @param code Virtuální kód klávesy. @param text Znak klávesy, u modifikátoru prázdný.
 */
static void sendKey(NSEventType type,NSEventModifierFlags flags,unsigned short code,NSString *text) {
    [NSApp sendEvent:[NSEvent keyEventWithType:type location:NSZeroPoint modifierFlags:flags
        timestamp:[[NSProcessInfo processInfo] systemUptime] windowNumber:[[NSApp keyWindow] windowNumber]
        context:nil characters:text charactersIgnoringModifiers:text isARepeat:NO keyCode:code]];
}

/** @brief Stiskne a pustí Cmd+W stejným pořadím událostí jako klávesnice.
 * SDL bere stav Cmd z vlastní události před písmenem, ne z příznaků písmene.
 * @return Události, které po něm přišly. @pre Existuje okno SDL. */
static Seen press() {
    @autoreleasepool {
        // 0x8 je bit levého Cmd (NX_DEVICELCMDKEYMASK), 55 kVK_Command a 13 kVK_ANSI_W.
        const NSEventModifierFlags cmd=NSEventModifierFlagCommand|0x8;
        sendKey(NSEventTypeFlagsChanged,cmd,55,@"");
        sendKey(NSEventTypeKeyDown,cmd,13,@"w");
        sendKey(NSEventTypeKeyUp,cmd,13,@"w");
        sendKey(NSEventTypeFlagsChanged,0,55,@"");
    }
    return pump(500);
}

/** @brief Spustí oba průchody. @return 0 při úspěchu, jinak 1 s popisem na stderr. */
int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr,"SDL_Init: %s\n",SDL_GetError()); return 1; }
    SDL_Window *window=SDL_CreateWindow("TapeMZ! menu test",320,200,SDL_WINDOW_RESIZABLE);
    if (!window) { std::fprintf(stderr,"SDL_CreateWindow: %s\n",SDL_GetError()); SDL_Quit(); return 1; }
    SDL_RaiseWindow(window);
    pump(1500);
    std::printf("SDL keyboard focus: %s\n",SDL_GetKeyboardFocus()==window ? "yes" : "no");
    const Seen before=press();
    const int released=desktop::releaseCloseShortcut();
    const Seen after=press();
    const int again=desktop::releaseCloseShortcut();
    std::printf("Cmd+W with the SDL menu: key %d, close %d\n",before.key,before.close);
    std::printf("Cmd+W after the change (%d items): key %d, close %d\n",released,after.key,after.close);
    const bool ok=before.close>0 && released==1 && again==0 && after.key==1 && after.close==0;
    if (!ok) std::fprintf(stderr,"Menu check failed\n");
    SDL_DestroyWindow(window);
    SDL_Quit();
    return ok ? 0 : 1;
}
