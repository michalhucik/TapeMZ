/**
 * @file mac_menu.mm
 * @brief Úprava systémové nabídky SDL na macOS (Objective-C++, jinde se nepřekládá).
 */
#include "mac_menu.hpp"
#import <AppKit/AppKit.h>

namespace desktop {
int releaseCloseShortcut() {
    int released=0;
    @autoreleasepool {
        for (NSMenuItem *menu in [[NSApp mainMenu] itemArray])
            for (NSMenuItem *item in [[menu submenu] itemArray])
                // Podle akce, ne podle názvu, ten se může v další verzi SDL změnit nebo přeložit.
                if ([item action]==@selector(performClose:) && [[item keyEquivalent] length]) {
                    [item setKeyEquivalent:@""];
                    ++released;
                }
    }
    return released;
}
}
