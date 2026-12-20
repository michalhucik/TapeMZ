/** @file rename.cpp
 * @brief Malé okno pro přejmenování jednoho programu na pásce. */
#include "rename.hpp"
#include "question.hpp"
#include "uikit/i18n.h"
#include "libs/mzf/mzf.h"
#include <SDL3/SDL.h>
#include <algorithm>

void RenameDialog::begin(const tape::Revision &r,bool jp) {
    ask=open=false;
    if (!r.doc || r.selected>=r.doc->count || !tape_entry_mzf(&r.doc->entries[r.selected],nullptr,0)) return;
    const auto &e=r.doc->entries[r.selected];
    version=r.version;
    row=r.selected;
    japanese=jp;
    char text[69];
    tape_entry_name(&e,jp,text);
    shown=text;
    SDL_strlcpy(name,text,sizeof name);
    const auto stop=std::find(e.header+1,e.header+1+MZF_FNAME_FULL_LENGTH,uint8_t(MZF_FNAME_TERMINATOR));
    exact=tape::sharpText(shown,jp,MZF_FILE_NAME_LENGTH,error)==tape::Bytes(e.header+1,stop);
    error.clear();
    blocker=r.renameBlocker();
    open=true;
}

tape::Bytes RenameDialog::check(const tape::Revision &r) {
    warning.clear();
    error=blocker;
    const auto *original=r.doc->entries[row].header+1;
    if (!error.empty()) return {};
    // Nezměněný text nesmí přepsat znaky, které zobrazení nahradilo.
    if (name==shown) return tape::Bytes(original,original+MZF_FNAME_FULL_LENGTH);
    const auto encoded=tape::sharpText(name,japanese,MZF_FILE_NAME_LENGTH,error);
    if (!error.empty()) return {};
    bool risk=false;
    auto result=tape::nameField(original,encoded,risk);
    if (risk) warning=_("The unused bytes of the name hold other data. Renaming overwrites them.");
    else if (!exact) warning=_("Some characters of the current name cannot be shown here. Renaming replaces them.");
    return result;
}

void RenameDialog::draw(const tape::Revision &r,bool jp) {
    if (ask) begin(r,jp);
    if (open && (version!=r.version || row!=r.selected || row>=r.doc->count)) open=false;
    if (!open) {
        question::rename(open,"",name,sizeof name,"",""); // Zavře okno, které zůstalo po změně pásky.
        return;
    }
    auto result=check(r);
    if (!question::rename(open,shown,name,sizeof name,error,warning)) return;
    // Text se v tomto snímku ještě mohl změnit.
    result=check(r);
    if (error.empty() && name!=shown) field=std::move(result);
}
