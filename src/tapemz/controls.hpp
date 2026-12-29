/** @file controls.hpp
 * @brief Prvky pracovních panelů nad uikitem a jejich rozvržení podle dostupné šířky. */
#pragma once
#include "uikit/toolbar.hpp"
#include "uikit/ui_fonts.h"
#include "uikit/ui_form.h"
#include <imgui.h>
#include <cstdio>
#include <initializer_list>
#include <string>

namespace controls {
namespace ui = ImGui;
/** @brief Největší šířka pole ve formuláři v logických pixelech, širší panel nechá zbytek volný. */
constexpr float fieldWidth=360;

/** @brief Formulář panelu: popisek vlevo, pole vpravo.
 * @details Šířka sloupce popisků vychází z popisků předaných předem a z popisků, které se kreslily v minulém snímku.
 * Panel s proměnnými poli je proto nemusí vyjmenovat všechny. Mimo formulář kreslí funkce tohoto modulu popisek nad pole.
 * @invariant Formuláře se nevnořují, dialog s vlastním formulářem se otevírá před ním nebo po něm.
 * Objekt žije v jednom snímku na zásobníku a jen v hlavním vlákně. */
class Form {
public:
    /** @brief Otevře formulář přes zbývající šířku okna.
     * @param name Identita formuláře v okně.
     * @param labels Přeložené popisky, které se mohou objevit. Sloupec se pak při změně voleb neposouvá.
     * @pre Hlavní vlákno uvnitř okna. */
    explicit Form(const char *name,std::initializer_list<const char *> labels={});
    /** @brief Uzavře formulář a zapamatuje si nejdelší popisek. */
    ~Form();
    Form(const Form &)=delete;
    Form &operator=(const Form &)=delete;

private:
    friend void row(const char *label);
    ImGuiID id; /**< Identita pro paměť popisků. */
    bool open=false; /**< Uikit formulář otevřel, v přeskočeném okně ne. */
    std::string widest; /**< Nejdelší popisek nakreslený v tomto snímku. */
};

/** @brief Vlastní rozsah ID pro jeden oddíl panelu.
 *
 * Prvky mají ID z popisku. Oddíly jednoho formuláře se kreslí do stejného okna, takže stejně pojmenované tlačítko
 * nebo pole ve dvou z nich by bez rozsahu mělo totéž ID a ImGui by jejich vstup zaměnil.
 * @invariant Žije v jednom snímku na zásobníku a jen v hlavním vlákně, rozsahy se smějí vnořovat. */
class Scope {
public:
    /** @brief Otevře rozsah. @param name Identita oddílu, jedinečná v okně. @pre Hlavní vlákno uvnitř okna. */
    explicit Scope(const char *name);
    /** @brief Uzavře rozsah. @pre Stejné okno jako při otevření. */
    ~Scope();
    Scope(const Scope &)=delete;
    Scope &operator=(const Scope &)=delete;
};

/** @brief Začne řádek s popiskem, další prvek dostane šířku pole.
 * @param label Přeložený popisek. @pre Hlavní vlákno uvnitř okna. */
void row(const char *label);
/** @brief Začne řádek od levé hrany formuláře, pro řadu tlačítek nebo text. @pre Hlavní vlákno uvnitř okna. */
void line();
/** @brief Začne řadu tlačítek odsazenou od předchozích polí. @pre Hlavní vlákno uvnitř okna. */
void commands();
/** @brief Nakreslí nadpis oddílu s linkou. @param caption Přeložený nadpis běžným písmem. @pre Hlavní vlákno uvnitř okna. */
void section(const char *caption);
/** @brief Nakreslí vysvětlivku pod předchozím polem. @param text Přeložený text. @pre Hlavní vlákno po prvku řádku. */
void hint(const char *text);
/** @brief Nakreslí vedlejší text přes celou šířku. @param text Přeložený text. @pre Hlavní vlákno uvnitř okna. */
void note(const char *text);
/** @brief Nakreslí vedlejší údaj na aktuálním místě řádku. Barva zakázaného prvku patří jen tomu, co nejde použít.
 * @param format Formát jako u printf s odpovídajícími argumenty. @pre Hlavní vlákno uvnitř okna. */
void secondary(const char *format,...) IM_FMTARGS(1);
/** @brief Nakreslí chybu přes celou šířku červeně. @param text Přeložený text. @pre Hlavní vlákno uvnitř okna. */
void problem(const char *text);

/** @brief Pokračuje na řádku, jen když se vejde celý další ovládací prvek.
 * @param label Platný vypůjčený popisek.
 * @param box Započítat čtvereček zaškrtávacího pole místo okrajů tlačítka.
 * @pre Aktivní panel v hlavním vlákně bezprostředně po předchozím prvku.
 * @return True, když prvek pokračuje na řádku. Při nedostatku místa zůstane kurzor na dalším řádku. */
bool beside(const char *label,bool box=false);

/** @brief Vykreslí tlačítko, dlouhý překlad zalomí.
 * @param label Platný vypůjčený překlad v UTF-8.
 * @param kind Druh tlačítka, hlavní akce smí být v panelu jedna.
 * @pre Hlavní vlákno uvnitř okna s místem alespoň na jeden znak a okraje.
 * @return True po stisku, jinak false. Poslední položkou zůstane tlačítko. */
bool action(const char *label,en_UI_BUTTON kind=UI_BUTTON_DEFAULT);

/** @brief Vykreslí zaškrtávací pole v místě kurzoru, dlouhý popisek zalomí do klikací plochy.
 * @param label Vypůjčený jednořádkový překlad v UTF-8 bez identifikátoru ImGui.
 * @param value Vypůjčený příznak měněný po aktivaci uživatelem.
 * @return True při změně hodnoty, jinak false. Poslední položkou je celé pole.
 * @pre Hlavní vlákno v otevřeném panelu s místem na čtvereček a alespoň jeden znak. */
bool check(const char *label,bool *value);
/** @brief Jako check(), ale na vlastním řádku ve sloupci polí. @param label Překlad. @param value Měněný příznak.
 * @return True při změně. @pre Hlavní vlákno uvnitř okna. */
bool option(const char *label,bool *value);

/** @brief Další zaškrtávací pole téhož řádku, při nedostatku místa pod předchozím. @param label Překlad. @param value Měněný příznak.
 * @return True při změně. @pre Hlavní vlákno hned po option() nebo also(). */
bool also(const char *label,bool *value);

/** @brief Řádek s výběrem ze seznamu. @param label Popisek a identita. @param value Index položky.
 * @param names Přeložené položky platné do návratu. @param count Jejich počet.
 * @return True po volbě jiné položky. @pre Hlavní vlákno uvnitř okna. */
bool choice(const char *label,int *value,const char *const *names,int count);
/** @brief Řádek s číslem a tlačítky kroku. Zápis z klávesnice platí až po dokončení pole.
 * @param label Popisek a identita. @param value Hodnota. @param min Nejmenší. @param max Největší. @param step Krok.
 * @param range Text za polem nebo NULL. @return True po změně. @pre Hlavní vlákno uvnitř okna. */
bool stepper(const char *label,int *value,int min,int max,int step,const char *range=nullptr);
/** @brief Řádek s desítkovým číslem, hodnota se mění hned při psaní.
 * @param label Popisek a identita. @param value Hodnota 0 až max. @param max Největší hodnota, určuje i šířku.
 * @return True po změně. @pre Hlavní vlákno uvnitř okna. */
bool number(const char *label,unsigned *value,unsigned max=4294967295u);
/** @brief Řádek se dvěma desítkovými čísly vedle sebe, hodnoty se mění hned při psaní.
 * @param label Popisek a identita. @param first První hodnota. @param second Druhá hodnota.
 * @param min Nejmenší hodnota. @param max Největší hodnota. @return True po změně. @pre Hlavní vlákno uvnitř okna. */
bool pair(const char *label,int *first,int *second,int min,int max);
/** @brief Řádek s posuvníkem, dvojklik vrátí výchozí hodnotu.
 * @param label Popisek a identita. @param value Hodnota. @param min Nejmenší. @param max Největší.
 * @param format Formát hodnoty podle printf. @param reset Výchozí hodnota.
 * @return True po změně. @pre Hlavní vlákno uvnitř okna. */
bool slider(const char *label,float *value,float min,float max,const char *format,float reset);
/** @brief Řádek se šestnáctkovým číslem, hodnota se mění hned při psaní.
 * @param label Popisek a identita. @param value Hodnota. @param digits Počet číslic 1 až 8.
 * @return True po změně. @pre Hlavní vlákno uvnitř okna. */
bool hex(const char *label,unsigned *value,int digits);
/** @brief Řádek s textovým polem. @param label Popisek a identita. @param buffer Měněný text v UTF-8.
 * @param size Velikost bufferu včetně ukončení. @param placeholder Zástupný text nebo NULL.
 * @return True po změně. @pre Hlavní vlákno uvnitř okna. */
bool text(const char *label,char *buffer,size_t size,const char *placeholder=nullptr);

/** @brief Řádek s měřidlem úrovně a značkou podržené špičky. Na mezi rozsahu je značka červená.
 * @param label Přeložený název kanálu. @param peak Úroveň 0 až 1. @param hold Podržená špička 0 až 1.
 * @pre Hlavní vlákno uvnitř okna. */
void level(const char *label,float peak,float hold);

/** @brief Nakreslí jen měřidlo z level(), do šířky nastavené pro další prvek.
 * @param peak Úroveň 0 až 1. @param hold Podržená špička 0 až 1. @pre Hlavní vlákno uvnitř okna. */
void levelBar(float peak,float hold);

/** @brief Rozbalovací oddíl s linkou. Předem nastavený stav (SetNextItemOpen) a klávesy fungují jako u uzlu ImGui.
 * @param label Přeložený nadpis a identita. @param unfolded Výchozí stav.
 * @return True, když je oddíl otevřený. Poslední položkou je nadpis. @pre Hlavní vlákno uvnitř okna. */
bool fold(const char *label,bool unfolded=false);

/** @brief Vykreslí popisek oddílu ve vedlejší barvě.
 * @param text Vypůjčený lokalizovaný text. Volat v aktivním okně ImGui.
 * @post Vrátí předchozí písmo. Funkce nemá chybový návrat. */
inline void captionText(const char *text) {
    ui::PushFont(nullptr,UI_FONT_SMALL);
    ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY),"%s",text);
    ui::PopFont();
}

/**
 * @brief Zobrazí vlastnost se zarovnanou hodnotou v písmu JetBrains Mono.
 * @param label Text názvu platný po dobu volání.
 * @param value Vypůjčená hodnota v UTF-8.
 * @pre Aktivní okno panelu. Obnovuje barvu i písmo, nic neukládá.
 * @post Pokud se dvojice vedle sebe nevejde, hodnota je pod popiskem.
 * Dlouhé hodnoty se zalomí. Poslední položkou je text hodnoty pro nápovědu. */
inline void property(const char *label,const std::string &value) {
    const auto x=ui::GetCursorPosX();
    const auto room=ui::GetContentRegionAvail().x;
    const auto text=ui::CalcTextSize(label).x+ui::GetStyle().ItemSpacing.x;
    const auto indent=text>tapeui::px(92) ? text : tapeui::px(92);
    ui::PushTextWrapPos(0);
    ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY),"%s",label);
    ui::PushFont(ui_font_mono(),16);
    if (indent+ui::CalcTextSize(value.c_str()).x<=room) ui::SameLine(x+indent);
    ui::TextUnformatted(value.c_str());
    ui::PopFont();
    ui::PopTextWrapPos();
}

/** @brief Formátuje adresu nebo délku do šestnáctkové soustavy.
 * @param n Nezáporná hodnota.
 * @param digits Minimální počet číslic v rozsahu 2 až 8.
 * @return Vlastní řetězec s příponou h. Bez vedlejších účinků. */
inline std::string hexNumber(unsigned n,int digits=4) {
    char text[16];
    std::snprintf(text,sizeof text,"%0*Xh",digits,n);
    return text;
}
}
