/**
 * @file test_mac_menu.mm
 * @brief Zkratky na macOS, které kromě programu zpracuje i nabídka SDL.
 *
 * Test posílá aplikaci stejné události klávesnice jako systém:
 * - Cmd+W s původní nabídkou SDL a po úpravě. První průchod hlídá i to, že pokus zavření opravdu vyvolá,
 *   jinak by druhý nic nedokazoval.
 * - Shift+Cmd+tečka musí dojít programu a nabídka na ni nesmí reagovat.
 * - Cmd+H skryje program, jiný význam proto mít nemá.
 *
 * Na programu nezávisí, cestu k mac_menu.hpp dá sestavení. Potřebuje přihlášenou plochu macOS.
 */
#include "mac_menu.hpp"
#include <SDL3/SDL.h>
#import <AppKit/AppKit.h>
#include <cstdio>

/** @brief Co program dostal po jednom stisku. */
struct Seen {
    int key=0;         /**< Stisky sledované klávesy se správnými modifikátory. */
    int close=0;       /**< Žádosti o zavření okna nebo konec programu. */
    bool hidden=false; /**< Systém po stisku program skryl. */
};

/**
 * @brief Zpracuje události SDL.
 * @param ms Doba čekání v ms. @param key Sledovaná klávesa. @param mods Modifikátory, které musí být stisknuté.
 * @return Počty sledovaných událostí a stav skrytí na konci.
 */
static Seen pump(Uint64 ms,SDL_Scancode key=SDL_SCANCODE_UNKNOWN,SDL_Keymod mods=SDL_KMOD_NONE) {
    Seen seen;
    const Uint64 end=SDL_GetTicks()+ms;
    while (SDL_GetTicks()<end) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type==SDL_EVENT_KEY_DOWN && event.key.scancode==key && (event.key.mod&mods)==mods) ++seen.key;
            if (event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED || event.type==SDL_EVENT_QUIT) ++seen.close;
        }
        SDL_Delay(5);
    }
    seen.hidden=[NSApp isHidden];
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

/**
 * @brief Stiskne a pustí klávesu s Cmd stejným pořadím událostí jako klávesnice.
 * SDL bere stav modifikátorů z vlastních událostí před klávesou, ne z příznaků klávesy.
 * @param code Virtuální kód klávesy. @param text Její znak. @param key Táž klávesa v SDL.
 * @param shift Přidá levý Shift.
 * @return Události, které po něm přišly. @pre Existuje okno SDL.
 */
static Seen press(unsigned short code,NSString *text,SDL_Scancode key,bool shift=false) {
    @autoreleasepool {
        // 0x8 a 0x2 jsou bity levého Cmd a Shiftu (NX_DEVICELCMDKEYMASK, NX_DEVICELSHIFTKEYMASK),
        // 55 a 56 jejich virtuální kódy.
        const NSEventModifierFlags cmd=NSEventModifierFlagCommand|0x8;
        const NSEventModifierFlags all=shift ? cmd|NSEventModifierFlagShift|0x2 : cmd;
        sendKey(NSEventTypeFlagsChanged,cmd,55,@"");
        if (shift) sendKey(NSEventTypeFlagsChanged,all,56,@"");
        sendKey(NSEventTypeKeyDown,all,code,text);
        sendKey(NSEventTypeKeyUp,all,code,text);
        if (shift) sendKey(NSEventTypeFlagsChanged,cmd,56,@"");
        sendKey(NSEventTypeFlagsChanged,0,55,@"");
    }
    return pump(500,key,shift ? SDL_Keymod(SDL_KMOD_LGUI|SDL_KMOD_LSHIFT) : SDL_KMOD_LGUI);
}

/** @brief Vypíše výsledek jednoho stisku. @param label Popis kroku. @param seen Zachycené události. */
static void report(const char *label,const Seen &seen) {
    std::printf("%s: key %d, close %d, hidden %s\n",label,seen.key,seen.close,seen.hidden ? "yes" : "no");
}

/** @brief Spustí všechny kroky. @return 0 při úspěchu, jinak 1 s popisem na stderr. */
int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr,"SDL_Init: %s\n",SDL_GetError()); return 1; }
    SDL_Window *window=SDL_CreateWindow("macOS menu test",320,200,SDL_WINDOW_RESIZABLE);
    if (!window) { std::fprintf(stderr,"SDL_CreateWindow: %s\n",SDL_GetError()); SDL_Quit(); return 1; }
    SDL_RaiseWindow(window);
    pump(1500);
    std::printf("SDL keyboard focus: %s\n",SDL_GetKeyboardFocus()==window ? "yes" : "no");
    // Virtuální kódy: 13 je W, 47 tečka a 4 H.
    const Seen before=press(13,@"w",SDL_SCANCODE_W);
    const int released=desktop::releaseCloseShortcut();
    const Seen after=press(13,@"w",SDL_SCANCODE_W);
    const int again=desktop::releaseCloseShortcut();
    const Seen dot=press(47,@".",SDL_SCANCODE_PERIOD,true);
    const Seen hide=press(4,@"h",SDL_SCANCODE_H); // Poslední, skryté okno už další klávesy nedostane.
    report("Cmd+W with the SDL menu",before);
    std::printf("Close items changed: %d\n",released);
    report("Cmd+W after the change",after);
    report("Shift+Cmd+Period",dot);
    report("Cmd+H",hide);
    const bool ok=before.close>0 && released==1 && again==0 && after.key==1 && after.close==0 && !after.hidden &&
        dot.key==1 && dot.close==0 && !dot.hidden && hide.hidden;
    if (!ok) std::fprintf(stderr,"Menu check failed\n");
    SDL_DestroyWindow(window);
    SDL_Quit();
    return ok ? 0 : 1;
}
