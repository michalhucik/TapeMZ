/**
 * @file dialogs_imgui.cpp
 * @brief Render sdílené vrstvy dialogů mzdisk GUI (kontrakt v dialogs_imgui.h).
 *
 * Modály staví z `ui_form_*` a `ui_dialog_footer_*` uikitu (uikit se
 * nemění). Vzory: `media_unsaved_dialog.cpp` (Cancel s výchozím fokusem,
 * destruktivní tlačítko bez Enteru, Enter mimo tlačítko = Cancel)
 * a `membrowser_fill_dialog.cpp` (formulář v modálu, Esc jen bez
 * aktivního prvku) emulátoru mz800new.
 *
 * Šířka těla modálu se počítá v témže snímku před `BeginPopupModal()`
 * a předává přes `ImGui::SetNextWindowContentSize()`: modál
 * s automatickou velikostí by jinak měřil zbývající šířku z minulého
 * snímku (zalamovaný text a linka patičky by se o snímek zpožďovaly
 * a modál by se nezúžil).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "../uikit/ui_fonts.h"
#include "../uikit/ui_form.h"
#include "../uikit/ui_scale.h"
#include "../uikit/ui_table_tool.h"
#include "../uikit/ui_tokens.h"

#include "../uikit/i18n.h"
#include "dialogs.h"
#include "dialogs_imgui.h"


/** @brief Kapacita jména popupu "<title>###<id>" včetně koncové nuly; delší titulek se ořízne. */
#define MZDISK_DLG_NAME_MAX 512

/** @brief Nejvýš řádků popisek / hodnota v jednom modálu (st_MZDISK_DLG_CONFIRM::rows); další se nekreslí. */
#define MZDISK_DLG_ROWS_MAX 8

/** @brief Počet viditelných řádků seznamu (buňky E a F); delší seznam má posuvník. */
#define MZDISK_DLG_LIST_ROWS 8

/** @brief Svislý vnitřní okraj seznamu v logických px. */
#define MZDISK_DLG_LIST_PAD_Y 4.0f

/** @brief Mezera mezi soubory v seznamu ztrát přesunu (logické px): odděluje jméno s údaji od dalšího jména. */
#define MZDISK_DLG_LIST_GROUP_GAP 12.0f

/** @brief Nejmenší šířka pole nového jména v modálu Rename v logických px. */
#define MZDISK_DLG_RENAME_FIELD_W 200.0f

/** @brief Doba od otevření dotazu na změněný soubor, po kterou je Overwrite zakázané, v s (dlg_guard_active()). */
#define MZDISK_DLG_GUARD_S 0.5

/** @brief Nejvýš tolik s započítá do MZDISK_DLG_GUARD_S jeden snímek, aby ji zaseknutý snímek nevyčerpal (dlg_guard_active()). */
#define MZDISK_DLG_GUARD_FRAME_MAX_S 0.1


/**
 * @brief Výsledek otevření popupu vrstvy (dlg_begin()).
 */
typedef enum en_MZDISK_DLG_BEGIN {
    MZDISK_DLG_BEGIN_NONE = 0,  /**< Nic se nekreslí: `*open == false`, nebo modál čeká na volný zásobník. */
    MZDISK_DLG_BEGIN_OPEN,      /**< Popup je otevřený a začatý; volající kreslí tělo a zavolá dlg_end(). */
    MZDISK_DLG_BEGIN_LOST       /**< BeginPopupModal() vrátil false: popup zavřel někdo jiný, nebo je okno skryté či
                                 *   úplně oříznuté (pak popup zůstává otevřený a příští snímek ho dlg_begin() zavře
                                 *   nebo znovu použije). `*open` je false; volající s volbou vrátí zrušení,
                                 *   chybový modál chybu ponechá (mzdisk_dlg_error()). */
} en_MZDISK_DLG_BEGIN;


/**
 * @brief Stav rozpracovaného formulářového modálu mezi mzdisk_dlg_form_begin() a mzdisk_dlg_form_end().
 *
 * @par Invarianty:
 * `active == true` právě mezi begin, které vrátilo true, a párovým end;
 * pak `open` ukazuje na řídicí příznak volajícího a popup je začatý.
 *
 * @par Vlastnictví a životnost:
 * `open` nevlastní; platí jen do mzdisk_dlg_form_end() téhož snímku.
 */
typedef struct st_MZDISK_DLG_FORM_STATE {
    bool active;        /**< Formulář je otevřený (begin vrátil true, end ještě neproběhl). */
    bool *open;         /**< Řídicí příznak volajícího (z begin). */
    bool appearing;     /**< Popup se v tomto snímku objevuje (Enter ze snímku otevření se nepočítá). */
    ImGuiID pid;        /**< ID popupu (klíč doplňkové šířky v s_dlg_store). */
    float body_w;       /**< Šířka těla modálu v px. */
} st_MZDISK_DLG_FORM_STATE;


/**
 * @brief Úložiště stavu modálů podle ID popupu: počítadlo snímků se vnucenou polohou (klíč = ID),
 *        doplňková šířka formuláře (klíč = ID + 1, float) a příznak "nad formulářem byl na konci
 *        minulého snímku otevřený popup" (klíč = ID + 2, bool; mzdisk_dlg_form_end()).
 *
 * Položky vznikají při prvním otevření modálu s daným ID a zůstávají
 * (jejich počet je omezený počtem různých modálů v oknech).
 */
static ImGuiStorage s_dlg_store;

/** @brief Rozpracovaný formulářový modál (jen jeden, modály se nevnořují). */
static st_MZDISK_DLG_FORM_STATE s_form;


/**
 * @brief Kdy se modál vrstvy naposled zavřel a kdy otevřel (dlg_note_closed(), dlg_note_opened()).
 *
 * @par Invarianty:
 * Čísla snímků platí jen pro kontext ImGui `ctx`; s jiným kontextem (testy)
 * se berou jako nikdy. Uplynulá doba patří naposled otevřenému modálu
 * (otevřený je nejvýš jeden, mzdisk_dlg_modal_busy()) a každý snímek se do
 * ní započítá nejvýš jednou.
 */
typedef struct st_MZDISK_DLG_TIMES {
    const ImGuiContext *ctx;    /**< Kontext, ve kterém údaje vznikly; nevlastní se, jen se porovnává. */
    int closed_frame;           /**< Snímek posledního zavření modálu. */
    int opened_frame;           /**< Snímek posledního otevření modálu. */
    int counted_frame;          /**< Snímek naposled započítaný do guard_s. */
    double guard_s;             /**< Započítaná doba od otevření v s (dlg_guard_active()). */
} st_MZDISK_DLG_TIMES;

/** @brief Časy otevření a zavření modálů vrstvy. */
static st_MZDISK_DLG_TIMES s_times = { NULL, -1, -1, -1, 0.0 };


/**
 * @brief Vrátí časy platné pro aktuální kontext ImGui; údaje jiného kontextu zahodí.
 * @return s_times.
 */
static st_MZDISK_DLG_TIMES &dlg_times ( void )
{
    if ( s_times.ctx != GImGui ) {
        s_times.ctx = GImGui;
        s_times.closed_frame = -1;
        s_times.opened_frame = -1;
        s_times.counted_frame = -1;
        s_times.guard_s = 0.0;
    }
    return s_times;
}


/** @brief Poznamená, že se v tomto snímku zavřel modál vrstvy (dlg_open_allowed()). */
static void dlg_note_closed ( void )
{
    dlg_times ().closed_frame = ImGui::GetFrameCount ();
}


/** @brief Poznamená otevření modálu; od něj běží MZDISK_DLG_GUARD_S (dlg_guard_active()). */
static void dlg_note_opened ( void )
{
    st_MZDISK_DLG_TIMES &t = dlg_times ();
    t.opened_frame = ImGui::GetFrameCount ();
    t.counted_frame = t.opened_frame;
    t.guard_s = 0.0;
}


/**
 * @brief Smí se v tomto snímku otevřít nový modál vrstvy?
 *
 * Nesmí, dokud je otevřený jiný (fronta), ani ve snímku, ve kterém se jiný
 * modál zavřel. Stejný modál má ve všech oknech stejné jméno, tedy stejné
 * okno ImGui a stejná ID tlačítek: kdyby se otevřel ještě v témže snímku,
 * platila by pro něj aktivace navigace (mezerník, Enter), která rozhodla ten
 * předchozí, a výchozí fokus by nedostal (okno se pro ImGui neobjevuje).
 * V dalším snímku je aktivace pryč a popup se otevírá jako nový.
 *
 * @return true = modál se smí otevřít.
 */
static bool dlg_open_allowed ( void )
{
    return !mzdisk_dlg_modal_busy () && dlg_times ().closed_frame != ImGui::GetFrameCount ();
}


/**
 * @brief Běží ještě ochranná doba MZDISK_DLG_GUARD_S po otevření modálu?
 *
 * Destruktivní tlačítko, které leží na místě tlačítka předchozího modálu, je
 * po tu dobu zakázané, takže ho nepotvrdí druhý klik dvojkliku. Sčítají se
 * trvání snímků ImGui (io.DeltaTime), ve kterých se modál kreslil: snímek,
 * ve kterém se otevřel (čtení nebo zápis disku), se nezapočítá a každý další
 * nejvýš MZDISK_DLG_GUARD_FRAME_MAX_S. Klik, který čekal ve frontě vstupu
 * během zaseknutého snímku, tak ochranu neobejde; při méně než 10 snímcích
 * za sekundu trvá ochrana déle než MZDISK_DLG_GUARD_S.
 *
 * @return true = ještě běží.
 * @pre Uvnitř modálu začatého dlg_begin().
 * @post Tento snímek je započítaný; další volání v něm dobu nemění.
 */
static bool dlg_guard_active ( void )
{
    st_MZDISK_DLG_TIMES &t = dlg_times ();
    const int now = ImGui::GetFrameCount ();
    if ( now - t.opened_frame > 1 && now != t.counted_frame ) {
        const double dt = ImGui::GetIO ().DeltaTime;
        t.guard_s += ( dt < MZDISK_DLG_GUARD_FRAME_MAX_S ) ? dt : MZDISK_DLG_GUARD_FRAME_MAX_S;
        t.counted_frame = now;
    }
    return t.guard_s < MZDISK_DLG_GUARD_S;
}


/**
 * @brief Složí jméno popupu "<title>###<id>" (ID nezávislé na překladu titulku).
 *
 * @param buf   Cíl; MZDISK_DLG_NAME_MAX bajtů.
 * @param title Titulek (kreslí se do první části "##"); NULL = "".
 * @param id    Stabilní ID bez "###".
 */
static void dlg_popup_name ( char *buf, const char *title, const char *id )
{
    const char *t = title ? title : "";
    const char *t_end = ImGui::FindRenderedTextEnd ( t );
    snprintf ( buf, MZDISK_DLG_NAME_MAX, "%.*s###%s", (int) ( t_end - t ), t, id );
}


bool mzdisk_dlg_modal_busy ( void )
{
    ImGuiWindow *top = ImGui::GetTopMostPopupModal ();
    return top && ( top->Active || top->WasActive );
}


void mzdisk_dlg_focus_host ( void )
{
    ImGuiWindow *win = ImGui::GetCurrentWindow ();
    ImGuiWindow *nav = GImGui->NavWindow;

    /* První snímek nového modálu je skrytý a leží v rohu hlavního okna, poloha se použije až potom. Modál by tam
     * dostal vlastní okno systému, ImGui by ho hned vložilo do hlavního okna a odpojené okno by ho zakrylo. */
    if ( win->Viewport ) ImGui::SetNextWindowViewport ( win->Viewport->ID );

    if ( !ImGui::IsWindowFocused ( ImGuiFocusedFlags_RootAndChildWindows ) ) {
        /* nemodální okno začaté uvnitř hostitele (Raw I/O, New Disk): FocusWindow() na hostitele by ho překryl */
        if ( nav && ImGui::IsWindowWithinBeginStackOf ( nav->RootWindow, win->RootWindow ) ) return;
        ImGui::FocusWindow ( win->RootWindow, ImGuiFocusRequestFlags_RestoreFocusedChild );
    }

    /* i při shodném fokusu ImGui: souborový dialog nad hlavním oknem nechá aktivní hlavní okno systému */
    ImGuiViewport *vp = win->Viewport;
    ImGuiPlatformIO &pio = ImGui::GetPlatformIO ();
    if ( !vp || !vp->PlatformWindowCreated || !pio.Platform_SetWindowFocus ) return;
    if ( vp->Flags & ImGuiViewportFlags_IsFocused ) return;
    for ( int n = 0; n < pio.Viewports.Size; n++ ) {
        if ( pio.Viewports[n]->Flags & ImGuiViewportFlags_IsFocused ) {
            pio.Platform_SetWindowFocus ( vp );
            /* Aktivace se pod X11 projeví až za několik snímků. ImGui by do té doby mělo hlavní okno za vyšší
             * a modál by do něj vložilo (UpdateTryMergeWindowIntoHostViewport()); zvednuté okno by ho pak zakrylo. */
            static_cast<ImGuiViewportP *> ( vp )->LastFocusedStampCount = ++GImGui->ViewportFocusedStampCount;
            return;
        }
    }
}


void mzdisk_dlg_main_focus_new_frame ( const char *name )
{
    const ImGuiContext &g = *GImGui;
    if ( g.NavWindow || g.OpenPopupStack.Size > 0 ) return;
    if ( !( ImGui::GetMainViewport ()->Flags & ImGuiViewportFlags_IsFocused ) ) return;
    ImGuiWindow *win = ImGui::FindWindowByName ( name );
    if ( win ) ImGui::FocusWindow ( win, ImGuiFocusRequestFlags_RestoreFocusedChild );
}


void mzdisk_dlg_window_class ( void )
{
    const ImGuiViewport *vp = ImGui::GetCurrentWindow ()->Viewport;
    ImGuiWindowClass wc;
    if ( vp && vp != ImGui::GetMainViewport () ) wc.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    ImGui::SetNextWindowClass ( &wc );
}


int mzdisk_dlg_message ( const char *id, bool *open, const char *title, const char *text )
{
    if ( !id || !open ) return -1;
    if ( *open ) {
        /* ID popupu jako v ui_message_modal(): "<title>###<id>" (hash jen části od "###") */
        char name[MZDISK_DLG_NAME_MAX];
        dlg_popup_name ( name, title, id );
        const ImGuiID pid = ImGui::GetCurrentWindow ()->GetID ( name );
        if ( !ImGui::IsPopupOpen ( pid, ImGuiPopupFlags_None ) ) {
            if ( !dlg_open_allowed () ) return -1;
            mzdisk_dlg_focus_host ();
        }
        mzdisk_dlg_window_class ();
    }
    const int r = ui_message_modal ( id, open, title ? title : "", text ? text : "" );
    if ( r != -1 ) dlg_note_closed ();
    return r;
}


/**
 * @brief Zavře popup s daným ID bez výsledku (volající nastavil `*open = false`).
 *
 * @param pid ID popupu (ImGuiWindow::GetID() jména v okně volajícího).
 * @post Popup i popupy otevřené nad ním jsou zavřené; fokus se vrátí oknu pod nimi.
 */
static void dlg_close_popup_id ( ImGuiID pid )
{
    ImGuiContext &g = *GImGui;
    for ( int n = 0; n < g.OpenPopupStack.Size; n++ ) {
        if ( g.OpenPopupStack[n].PopupId == pid ) {
            ImGui::ClosePopupToLevel ( n, true );
            dlg_note_closed ();
            return;
        }
    }
}


/**
 * @brief Společné otevření modálu vrstvy: fronta, počítadlo polohy, šířka těla, okraj a BeginPopupModal().
 *
 * Při `*open` a zavřeném popupu ho otevře jen při volném zásobníku modálů
 * a ne ve snímku, kdy se jiný modál zavřel (dlg_open_allowed()), dá fokus oknu volajícího (mzdisk_dlg_focus_host()), nastaví
 * počítadlo polohy na UI_MODAL_RECENTER_FRAMES a ohlásí otevření přes @p just_opened. Při `*open == false` otevřený
 * popup zavře bez výsledku. Uvnitř začatého popupu platí rozestupy
 * ui_layout_push().
 *
 * @param id          Stabilní ID modálu bez "###".
 * @param title       Přeložený titulek.
 * @param open        Řídicí příznak; nesmí být NULL.
 * @param body_w      Šířka těla v px (ImGui::SetNextWindowContentSize()); <= 0 = automaticky.
 * @param just_opened Výstup: true = popup se v tomto volání otevřel; smí být NULL.
 * @param out_pid     Výstup: ID popupu; smí být NULL.
 * @return Hodnota en_MZDISK_DLG_BEGIN. Při MZDISK_DLG_BEGIN_OPEN MUSÍ volající zavolat dlg_end().
 * @pre Uvnitř okna volajícího, UI vlákno.
 * @post Při MZDISK_DLG_BEGIN_LOST je `*open == false`.
 */
static int dlg_begin ( const char *id, const char *title, bool *open, float body_w, bool *just_opened,
                       ImGuiID *out_pid )
{
    if ( just_opened ) *just_opened = false;
    char name[MZDISK_DLG_NAME_MAX];
    dlg_popup_name ( name, title, id );
    ImGuiWindow *win = ImGui::GetCurrentWindow ();
    const ImGuiID pid = win->GetID ( name );
    if ( out_pid ) *out_pid = pid;
    const bool is_open = ImGui::IsPopupOpen ( pid, ImGuiPopupFlags_None );

    if ( !*open ) {
        if ( is_open ) dlg_close_popup_id ( pid );
        return MZDISK_DLG_BEGIN_NONE;
    }
    if ( !is_open ) {
        /* OpenPopup() z jiného okna by otevřený modál zavřel: čekat; čekat i ve snímku, kdy se jiný zavřel */
        if ( !dlg_open_allowed () ) return MZDISK_DLG_BEGIN_NONE;
        mzdisk_dlg_focus_host ();
        ImGui::OpenPopupEx ( pid );
        dlg_note_opened ();
        s_dlg_store.SetInt ( pid, UI_MODAL_RECENTER_FRAMES );
        if ( just_opened ) *just_opened = true;
    }

    /* nad oknem, které se ptá; poloha se drží, dokud se velikost neustálí */
    ui_modal_center_next ( s_dlg_store.GetIntRef ( pid, 0 ) );
    mzdisk_dlg_window_class ();
    if ( body_w > 0.0f ) ImGui::SetNextWindowContentSize ( ImVec2 ( ceilf ( body_w ), 0.0f ) );
    ImGui::PushStyleVar ( ImGuiStyleVar_WindowPadding, ImVec2 ( ui_px ( UI_WINDOW_PAD ), ui_px ( UI_WINDOW_PAD ) ) );
    if ( !ImGui::BeginPopupModal ( name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
        ImGui::PopStyleVar ();
        /* popup zavřel někdo jiný, nebo je okno skryté či úplně oříznuté: volající s volbou to bere jako Cancel */
        *open = false;
        return MZDISK_DLG_BEGIN_LOST;
    }
    ui_layout_push ();
    return MZDISK_DLG_BEGIN_OPEN;
}


/**
 * @brief Uzavře modál začatý dlg_begin(); při výsledku zamkne klávesy a popup zavře.
 *
 * @param close true = modál v tomto snímku rozhodl: ui_modal_consume_keys(),
 *              ImGui::CloseCurrentPopup() a další modál nejdřív v příštím
 *              snímku (dlg_open_allowed()).
 * @pre dlg_begin() vrátilo MZDISK_DLG_BEGIN_OPEN v tomto snímku.
 */
static void dlg_end ( bool close )
{
    ui_layout_pop ();
    if ( close ) {
        /* Enter nebo Esc, které modál vyřídil, nedostane okno pod ním */
        ui_modal_consume_keys ();
        ImGui::CloseCurrentPopup ();
        dlg_note_closed ();
    }
    ImGui::EndPopup ();
    ImGui::PopStyleVar ();
}


/**
 * @brief Zalomí text jen na mezerách a na '\n'; volitelně ho nakreslí, vždy vrátí šířku nejdelšího řádku.
 *
 * Kopie `ut_text_wrapped_at_spaces()` z `ui_table_tool.cpp` (uikit je
 * statická, kopie se nemění) doplněná o měření: ImGui zalamuje i za
 * interpunkcí před písmenem ("d12-missing." / "mzf"), tady se řádek láme
 * jen mezi slovy oddělenými mezerou; slovo, které se samo nevejde, zalomí
 * ImGui po svém. Mezery na okrajích zalomeného řádku se nekreslí, prázdný
 * řádek ('\n\n') zůstane. Mezi řádky není mezera položek (každý řádek je
 * samostatná položka), platí jen za posledním.
 *
 * @param text   Text (UTF-8); NULL = nic.
 * @param wrap_w Šířka řádku v px (> 0).
 * @param draw   true = kreslit; false = jen měřit.
 * @return Šířka nejdelšího řádku v px (slovo širší než řádek se počítá jako @p wrap_w).
 * @pre Uvnitř snímku ImGui (při kreslení uvnitř okna); aktuální písmo je písmo textu.
 */
static float dlg_wrap_text ( const char *text, float wrap_w, bool draw )
{
    if ( !text ) return 0.0f;
    float max_w = 0.0f;
    const char *end = text + strlen ( text );
    const char *s = text;
    bool spacing_pushed = false;
    if ( draw ) {
        /* mezi řádky bez mezery položek; poslední řádek se kreslí už s mezerou stylu */
        ImGui::PushStyleVar ( ImGuiStyleVar_ItemSpacing, ImVec2 ( ImGui::GetStyle ().ItemSpacing.x, 0.0f ) );
        spacing_pushed = true;
    }
    for ( ;; ) {
        const char *para_end = (const char *) memchr ( s, '\n', (size_t) ( end - s ) );
        if ( !para_end ) para_end = end;
        const char *line = s;
        for ( ;; ) {
            /* nejdelší začátek řádku, který končí před mezerou a vejde se */
            const char *cut = NULL;
            const char *p = line;
            float cut_w = 0.0f;
            while ( p < para_end ) {
                const char *we = p;
                while ( we < para_end && *we != ' ' ) we++;
                const float w = ImGui::CalcTextSize ( line, we ).x;
                if ( w > wrap_w ) break;
                cut = we;
                cut_w = w;
                p = we;
                while ( p < para_end && *p == ' ' ) p++;
            }
            /* první slovo širší než řádek zalomí ImGui (jinak by přečnívalo) */
            const bool too_long = ( cut == NULL );
            if ( too_long ) {
                cut = line;
                while ( cut < para_end && *cut != ' ' ) cut++;
                cut_w = wrap_w;
            }
            if ( cut_w > max_w ) max_w = cut_w;
            const char *next = cut;
            while ( next < para_end && *next == ' ' ) next++;
            if ( draw ) {
                /* poslední řádek celého textu: mezera položek za ním jako za každým textem */
                if ( next >= para_end && para_end >= end && spacing_pushed ) {
                    ImGui::PopStyleVar ();
                    spacing_pushed = false;
                }
                if ( too_long ) {
                    ImGui::PushTextWrapPos ( ImGui::GetCursorPosX () + wrap_w );
                    ImGui::TextUnformatted ( line, cut );
                    ImGui::PopTextWrapPos ();
                } else {
                    ImGui::TextUnformatted ( line, cut );
                }
            }
            line = next;
            if ( line >= para_end ) break;
        }
        if ( para_end >= end ) break;
        s = para_end + 1;
    }
    if ( spacing_pushed ) ImGui::PopStyleVar ();
    return max_w;
}


void mzdisk_dlg_text_wrapped ( const char *text )
{
    (void) dlg_wrap_text ( text, ui_px ( UI_CONFIRM_WRAP ), true );
}


/**
 * @brief Šířka textu neproporcionálním písmem (JetBrains Mono, velikost UI_FONT_BASE).
 * @param text Text; NULL = 0.
 * @return Šířka v px (bez neproporcionálního písma základním písmem).
 * @pre Uvnitř snímku ImGui.
 */
static float dlg_mono_w ( const char *text )
{
    if ( !text ) return 0.0f;
    UiMonoFontScope mono;
    return ImGui::CalcTextSize ( text ).x;
}


/**
 * @brief Šířka textu malým písmem (UI_FONT_SMALL), jako hláška nebo nápověda.
 * @param text Text; NULL = 0.
 * @return Šířka v px.
 * @pre Uvnitř snímku ImGui.
 */
static float dlg_small_w ( const char *text )
{
    if ( !text ) return 0.0f;
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    const float w = ImGui::CalcTextSize ( text ).x;
    ImGui::PopFont ();
    return w;
}


/**
 * @brief Šířka těla, kterou potřebuje titulek v liště, aby se nezalomil ani neořízl.
 * @param title Přeložený titulek; NULL = 0.
 * @return Šířka v px (titulek + okraje lišty - okraje těla).
 * @pre Uvnitř snímku ImGui, se stylem, se kterým se kreslí popup.
 */
static float dlg_title_need ( const char *title )
{
    if ( !title ) return 0.0f;
    const float tw = ImGui::CalcTextSize ( title, NULL, true ).x;
    return tw + 2.0f * ImGui::GetStyle ().FramePadding.x - 2.0f * ui_px ( UI_WINDOW_PAD );
}


/**
 * @brief Šířka řady tlačítek patičky pro tělo široké @p content_w.
 *
 * Tlačítka patičky mají stejnou šířku (nejširší popisek +
 * UI_FOOTER_BUTTON_PAD_W, nejméně UI_FOOTER_BUTTON_MIN_W). Vejde-li se
 * taková řada do max(@p content_w, UI_CONFIRM_WRAP), vrací její šířku;
 * jinak šířku řady, kde má každé tlačítko šířku podle svého popisku
 * (delší překlad: tělo užší a patička v režimu
 * ui_dialog_footer_set_next_fit_width()).
 *
 * @param labels     Popisky tlačítek (tvar `_L()`).
 * @param count      Počet popisků.
 * @param content_w  Šířka ostatního obsahu těla v px.
 * @return Šířka řady v px.
 * @pre Uvnitř snímku ImGui.
 */
static float dlg_footer_need ( const char *const *labels, int count, float content_w )
{
    if ( !labels || count <= 0 ) return 0.0f;
    const float gap = ui_px ( UI_ROW_GAP );
    const float pad = ui_px ( UI_FOOTER_BUTTON_PAD_W );
    float widest = 0.0f;
    float per_label = 0.0f;
    for ( int i = 0; i < count; i++ ) {
        const float lw = labels[i] ? ImGui::CalcTextSize ( labels[i], NULL, true ).x : 0.0f;
        if ( lw > widest ) widest = lw;
        per_label += ceilf ( lw ) + pad;
    }
    float btn_w = ceilf ( widest ) + pad;
    if ( btn_w < ui_px ( UI_FOOTER_BUTTON_MIN_W ) ) btn_w = ui_px ( UI_FOOTER_BUTTON_MIN_W );
    const float gaps = gap * (float) ( count - 1 );
    const float equal = btn_w * (float) count + gaps;
    const float limit = ( content_w > ui_px ( UI_CONFIRM_WRAP ) ) ? content_w : ui_px ( UI_CONFIRM_WRAP );
    return ( equal <= limit + 0.5f ) ? equal : per_label + gaps;
}


/**
 * @brief Šířka těla modálu: nejširší z obsahu, řady tlačítek a titulku.
 * @param title     Přeložený titulek.
 * @param content_w Šířka obsahu těla v px.
 * @param labels    Popisky tlačítek patičky.
 * @param count     Počet popisků.
 * @return Šířka v px, zaokrouhlená nahoru.
 */
static float dlg_body_width ( const char *title, float content_w, const char *const *labels, int count )
{
    float w = content_w;
    const float f = dlg_footer_need ( labels, count, content_w );
    if ( f > w ) w = f;
    const float t = dlg_title_need ( title );
    if ( t > w ) w = t;
    return ceilf ( w );
}


/**
 * @brief Šířka řádků popisek / hodnota (ui_form) a sloupce hodnot.
 *
 * @param rows        Řádky; smí být NULL.
 * @param count       Počet řádků.
 * @param values_need Výstup: šířka sloupce hodnot v px (nejširší hodnota, nejvýš UI_CONFIRM_WRAP,
 *                    nejméně UI_FORM_CONTROL_MIN_W jako ui_form_begin()).
 * @return Šířka formuláře v px; 0 bez řádků.
 * @pre Uvnitř snímku ImGui.
 */
static float dlg_rows_width ( const st_MZDISK_DLG_ROW *rows, int count, float *values_need )
{
    *values_need = 0.0f;
    if ( !rows || count <= 0 ) return 0.0f;
    if ( count > MZDISK_DLG_ROWS_MAX ) count = MZDISK_DLG_ROWS_MAX;
    float label_w = 0.0f, value_w = 0.0f;
    for ( int i = 0; i < count; i++ ) {
        const float lw = rows[i].label ? ImGui::CalcTextSize ( rows[i].label ).x : 0.0f;
        if ( lw > label_w ) label_w = lw;
        const char *v = rows[i].value ? rows[i].value : "";
        const float vw = rows[i].mono ? dlg_mono_w ( v ) : ImGui::CalcTextSize ( v ).x;
        if ( vw > value_w ) value_w = vw;
    }
    value_w = ceilf ( value_w );
    if ( value_w > ui_px ( UI_CONFIRM_WRAP ) ) value_w = ui_px ( UI_CONFIRM_WRAP );
    if ( value_w < ui_px ( UI_FORM_CONTROL_MIN_W ) ) value_w = ui_px ( UI_FORM_CONTROL_MIN_W );
    *values_need = value_w;
    const float label_col = ( label_w > 0.0f ) ? ceilf ( label_w ) + ui_px ( UI_FORM_LABEL_GAP ) : 0.0f;
    return label_col + value_w;
}


/**
 * @brief Nakreslí řádky popisek / hodnota (popisek hlavní barvou, hodnota vedlejší nebo jantarově, zalomená na sloupec hodnot).
 *
 * @param form_id     ID formuláře.
 * @param rows        Řádky; smí být NULL.
 * @param count       Počet řádků (nejvýš MZDISK_DLG_ROWS_MAX).
 * @param values_need Šířka sloupce hodnot z dlg_rows_width().
 * @pre Uvnitř začatého modálu; šířka těla odpovídá dlg_rows_width().
 */
static void dlg_rows ( const char *form_id, const st_MZDISK_DLG_ROW *rows, int count, float values_need )
{
    if ( !rows || count <= 0 ) return;
    if ( count > MZDISK_DLG_ROWS_MAX ) count = MZDISK_DLG_ROWS_MAX;
    const char *labels[MZDISK_DLG_ROWS_MAX];
    for ( int i = 0; i < count; i++ ) labels[i] = rows[i].label;
    ui_form_set_next_control_need ( values_need );
    if ( !ui_form_begin ( form_id, labels, count ) ) return;
    for ( int i = 0; i < count; i++ ) {
        ui_form_row ( rows[i].label );
        ImGui::PushStyleColor ( ImGuiCol_Text, rows[i].warn ? UI_COL_AMBER : UI_COL_TEXT_SECONDARY );
        ImGui::PushTextWrapPos ( ImGui::GetCursorPosX () + ui_form_control_width () );
        if ( rows[i].mono ) {
            UiMonoFontScope mono;
            ImGui::TextUnformatted ( rows[i].value ? rows[i].value : "" );
        } else {
            ImGui::TextUnformatted ( rows[i].value ? rows[i].value : "" );
        }
        ImGui::PopTextWrapPos ();
        ImGui::PopStyleColor ();
    }
    ui_form_end ();
}


/**
 * @brief Šířka seznamu (buňky E a F) včetně okrajů a posuvníku.
 * @param items  Položky; smí být NULL.
 * @param errors Chyby pod položkami; smí být NULL.
 * @param count  Počet položek.
 * @return Šířka v px, nejvýš UI_CONFIRM_WRAP; 0 bez položek.
 * @pre Uvnitř snímku ImGui.
 */
static float dlg_list_width ( const char *const *items, const char *const *errors, int count )
{
    if ( !items || count <= 0 ) return 0.0f;
    float w = 0.0f;
    for ( int i = 0; i < count; i++ ) {
        const float iw = dlg_mono_w ( items[i] ? items[i] : "" );
        if ( iw > w ) w = iw;
        if ( errors && errors[i] && errors[i][0] ) {
            const float ew = dlg_small_w ( errors[i] );
            if ( ew > w ) w = ew;
        }
    }
    w = ceilf ( w ) + 2.0f * ui_px ( UI_CONTROL_PAD_X ) + 2.0f * ui_border_px ();
    if ( count > MZDISK_DLG_LIST_ROWS ) w += ImGui::GetStyle ().ScrollbarSize;
    if ( w > ui_px ( UI_CONFIRM_WRAP ) ) w = ui_px ( UI_CONFIRM_WRAP );
    return w;
}


/**
 * @brief Nakreslí seznam ve vnořeném okně s okrajem (buňka F, seznam disků v E).
 *
 * Plocha UI_COL_PANEL, okraj UI_COL_BORDER, řádky neproporcionálním
 * písmem, mezi položkami @p item_gap; chyba položky leží pod jménem malým písmem
 * barvou @p note_col a zalamuje se na vnitřní šířku seznamu (může mít
 * víc řádků, např. chyba uložení s cestou obnovovací kopie). Výška je
 * součet prvních MZDISK_DLG_LIST_ROWS položek včetně všech řádků jejich
 * chyb (měřeno CalcTextSize se stejnou šířkou zalomení jako při kreslení),
 * delší seznam má svislý posuvník.
 *
 * @param child_id ID vnořeného okna.
 * @param items    Položky; smí být NULL.
 * @param errors   Chyby pod položkami (index jako @p items); smí být NULL.
 * @param count    Počet položek.
 * @param width    Šířka seznamu v px (šířka těla).
 * @param note_col Barva textu pod položkou (chyba červeně, údaj souboru vedlejší barvou).
 * @param item_gap Mezera mezi položkami v px (výška seznamu s ní počítá).
 * @pre Uvnitř začatého modálu.
 */
static void dlg_list ( const char *child_id, const char *const *items, const char *const *errors, int count,
                       float width, ImU32 note_col = UI_COL_RED_TEXT, float item_gap = 0.0f )
{
    if ( !items || count <= 0 ) return;
    float line_h = 0.0f;
    {
        UiMonoFontScope mono;
        line_h = ImGui::GetTextLineHeight ();
    }
    const float pad_x = ui_px ( UI_CONTROL_PAD_X );
    const float pad_y = ui_px ( MZDISK_DLG_LIST_PAD_Y );
    const int shown = ( count < MZDISK_DLG_LIST_ROWS ) ? count : MZDISK_DLG_LIST_ROWS;
    /* vnitřní šířka pro zalomení chyby: bez okrajů, vodorovné výplně a případného posuvníku */
    float wrap_w = width - 2.0f * pad_x - 2.0f * ui_border_px ();
    if ( count > MZDISK_DLG_LIST_ROWS ) wrap_w -= ImGui::GetStyle ().ScrollbarSize;
    if ( wrap_w < 1.0f ) wrap_w = 1.0f;
    /* dolní okraj jen u seznamu bez posuvníku: u delšího by v něm prosvítal začátek další položky
     * (okraj na konci obsahu se ukáže po posunu na konec) */
    float h = ( ( count > MZDISK_DLG_LIST_ROWS ) ? 1.0f : 2.0f ) * pad_y + 2.0f * ui_border_px ();
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    for ( int i = 0; i < shown; i++ ) {
        h += line_h + ( i > 0 ? item_gap : 0.0f );
        if ( errors && errors[i] && errors[i][0] ) h += ImGui::CalcTextSize ( errors[i], NULL, false, wrap_w ).y;
    }
    ImGui::PopFont ();

    ImGui::PushStyleColor ( ImGuiCol_ChildBg, UI_COL_PANEL );
    ImGui::PushStyleColor ( ImGuiCol_Border, UI_COL_BORDER );
    ImGui::PushStyleVar ( ImGuiStyleVar_ChildBorderSize, ui_border_px () );
    /* svislý okraj je obsah (Dummy nahoře a dole), ne WindowPadding: ImGui ořezává obsah až v polovině
     * okraje, takže by pod osmým řádkem prosvítal kus devátého */
    ImGui::PushStyleVar ( ImGuiStyleVar_WindowPadding, ImVec2 ( pad_x, 0.0f ) );
    ImGui::PushStyleVar ( ImGuiStyleVar_ItemSpacing, ImVec2 ( ImGui::GetStyle ().ItemSpacing.x, 0.0f ) );
    if ( ImGui::BeginChild ( child_id, ImVec2 ( width, ceilf ( h ) ), ImGuiChildFlags_Borders,
                             ( count > MZDISK_DLG_LIST_ROWS ) ? 0 : ImGuiWindowFlags_NoScrollbar ) ) {
        ImGui::Dummy ( ImVec2 ( 0.0f, pad_y ) );
        for ( int i = 0; i < count; i++ ) {
            if ( i > 0 && item_gap > 0.0f ) ImGui::Dummy ( ImVec2 ( 0.0f, item_gap ) );
            {
                UiMonoFontScope mono;
                ImGui::TextUnformatted ( items[i] ? items[i] : "" );
            }
            if ( errors && errors[i] && errors[i][0] ) {
                ImGui::PushFont ( NULL, UI_FONT_SMALL );
                ImGui::PushStyleColor ( ImGuiCol_Text, note_col );
                ImGui::PushTextWrapPos ( ImGui::GetCursorPosX () + wrap_w );
                ImGui::TextUnformatted ( errors[i] );
                ImGui::PopTextWrapPos ();
                ImGui::PopStyleColor ();
                ImGui::PopFont ();
            }
        }
        ImGui::Dummy ( ImVec2 ( 0.0f, pad_y ) );
    }
    ImGui::EndChild ();
    ImGui::PopStyleVar ( 3 );
    ImGui::PopStyleColor ( 2 );
}


/**
 * @brief Enter v modálu s destruktivní akcí, který nic jiného nevyřídil: má znamenat Cancel.
 *
 * Enter, který aktivoval prvek s fokusem navigace (tlačítko patičky,
 * zaškrtávátko), vyřídí ten prvek; jinak (fokus nikde nebo na prvku,
 * který na Enter nereaguje) je Enter Cancel, pokud fokus nestojí na
 * destruktivním tlačítku (vzor media_unsaved_dialog.cpp:200-204).
 *
 * @param appearing  Modál se v tomto snímku objevuje (Enter z něj se nepočítá).
 * @param action_id  ID destruktivního tlačítka.
 * @return true = Enter má zrušit modál.
 * @pre Uvnitř začatého modálu, po tlačítkách patičky.
 */
static bool dlg_enter_cancels ( bool appearing, ImGuiID action_id )
{
    if ( appearing ) return false;
    if ( !ImGui::IsKeyPressed ( ImGuiKey_Enter, false ) && !ImGui::IsKeyPressed ( ImGuiKey_KeypadEnter, false ) )
        return false;
    if ( GImGui->NavActivateId != 0 ) return false;
    return ImGui::GetFocusID () != action_id;
}


/**
 * @brief Esc ruší modál, ale ne ten stisk, který modál otevřel.
 *
 * Esc smí modál otevřít (konec editace Hexdumpu se změnou ukáže dotaz): tentýž stisk platí celý snímek a modál by
 * hned zavřel, takže by dotaz nebyl vidět a Esc by nic neudělal.
 *
 * @return true = Esc stisknutý v některém ze snímků po otevření.
 * @pre Uvnitř začatého modálu.
 */
static bool dlg_esc ( void )
{
    return !ImGui::IsWindowAppearing () && ImGui::IsKeyPressed ( ImGuiKey_Escape, false );
}


int mzdisk_dlg_confirm ( const char *id, bool *open, const st_MZDISK_DLG_CONFIRM *c )
{
    if ( !id || !open || !c || !c->title || !c->confirm_label ) return -1;
    const char *cancel = _L ( "Cancel" );
    const char *labels[2] = { cancel, c->confirm_label };
    const bool has_warning = c->warning && c->warning[0];

    float body_w = 0.0f, values_need = 0.0f;
    if ( *open ) {
        float content = dlg_wrap_text ( c->text, ui_px ( UI_CONFIRM_WRAP ), false );
        const float rows_w = dlg_rows_width ( c->rows, c->row_count, &values_need );
        if ( rows_w > content ) content = rows_w;
        if ( has_warning ) {
            float ww = dlg_small_w ( c->warning );
            if ( ww > ui_px ( UI_CONFIRM_WRAP ) ) ww = ui_px ( UI_CONFIRM_WRAP );
            if ( ww > content ) content = ww;
        }
        body_w = dlg_body_width ( c->title, content, labels, 2 );
    }

    const int st = dlg_begin ( id, c->title, open, body_w, NULL, NULL );
    if ( st == MZDISK_DLG_BEGIN_NONE ) return -1;
    if ( st == MZDISK_DLG_BEGIN_LOST ) return 0;

    const bool appearing = ImGui::IsWindowAppearing ();
    if ( c->text && c->text[0] ) mzdisk_dlg_text_wrapped ( c->text );
    dlg_rows ( "dlg_confirm_rows", c->rows, c->row_count, values_need );

    st_UI_FOOTER_MESSAGE msg;
    msg.text = c->warning;
    msg.tone = c->warning_tone;
    ui_dialog_footer_set_next_fit_width ( body_w );
    if ( has_warning ) {
        ui_dialog_footer_begin_messages ( &msg, 1, labels, 2 );
    } else {
        ui_dialog_footer_begin ( NULL, labels, 2 );
    }
    bool do_cancel = ui_dialog_footer_button ( cancel, UI_BUTTON_DEFAULT );
    bool do_ok = false;
    ImGuiID action_id = 0;
    if ( c->destructive ) {
        /* Cancel má výchozí fokus navigace a ten je vidět i po otevření myší: uživatel vidí, kam jde Enter */
        ImGui::SetItemDefaultFocus ();
        ImGui::SetNavCursorVisible ( true );
        do_ok = ui_dialog_footer_button_ex ( c->confirm_label, UI_BUTTON_DANGER, false );
        action_id = ImGui::GetItemID ();
    } else {
        do_ok = ui_dialog_footer_button ( c->confirm_label, UI_BUTTON_PRIMARY );
        ImGui::SetItemDefaultFocus ();
    }
    ui_dialog_footer_end ();

    if ( dlg_esc () ) do_cancel = true;
    if ( c->destructive && dlg_enter_cancels ( appearing, action_id ) ) do_cancel = true;

    const int result = do_cancel ? 0 : ( do_ok ? 1 : -1 );
    dlg_end ( result != -1 );
    if ( result != -1 ) *open = false;
    return result;
}


int mzdisk_dlg_confirm_list ( const char *id, bool *open, const char *title, const char *const *items,
                              int item_count, const char *confirm_label )
{
    if ( !id || !open || !title || !confirm_label ) return -1;
    if ( !items ) item_count = 0;
    const char *cancel = _L ( "Cancel" );
    const char *labels[2] = { cancel, confirm_label };

    float body_w = 0.0f;
    if ( *open ) {
        body_w = dlg_body_width ( title, dlg_list_width ( items, NULL, item_count ), labels, 2 );
    }

    const int st = dlg_begin ( id, title, open, body_w, NULL, NULL );
    if ( st == MZDISK_DLG_BEGIN_NONE ) return -1;
    if ( st == MZDISK_DLG_BEGIN_LOST ) return 0;

    const bool appearing = ImGui::IsWindowAppearing ();
    dlg_list ( "##dlg_list", items, NULL, item_count, body_w );

    ui_dialog_footer_set_next_fit_width ( body_w );
    ui_dialog_footer_begin ( NULL, labels, 2 );
    bool do_cancel = ui_dialog_footer_button ( cancel, UI_BUTTON_DEFAULT );
    ImGui::SetItemDefaultFocus ();
    ImGui::SetNavCursorVisible ( true );
    const bool do_ok = ui_dialog_footer_button_ex ( confirm_label, UI_BUTTON_DANGER, false );
    const ImGuiID action_id = ImGui::GetItemID ();
    ui_dialog_footer_end ();

    if ( dlg_esc () ) do_cancel = true;
    if ( dlg_enter_cancels ( appearing, action_id ) ) do_cancel = true;

    const int result = do_cancel ? 0 : ( do_ok ? 1 : -1 );
    dlg_end ( result != -1 );
    if ( result != -1 ) *open = false;
    return result;
}


int mzdisk_dlg_move_loss ( const char *id, bool *open, const char *text, const char *const *items,
                           const char *const *details, int item_count, const char *note, bool allow_move )
{
    if ( !id || !open ) return MZDISK_DLG_LOSS_PENDING;
    if ( !items ) item_count = 0;
    const char *title = _ ( "Move files" );
    const char *l_cancel = _L ( "Cancel" );
    const char *l_copy = _L ( "Copy" );
    const char *l_move = _L ( "Move anyway" );
    const char *labels[3] = { l_cancel, l_copy, l_move };
    const int n_buttons = allow_move ? 3 : 2;

    float body_w = 0.0f;
    if ( *open ) {
        float content = dlg_wrap_text ( text, ui_px ( UI_CONFIRM_WRAP ), false );
        const float note_w = dlg_wrap_text ( note, ui_px ( UI_CONFIRM_WRAP ), false );
        const float list_w = dlg_list_width ( items, details, item_count );
        if ( note_w > content ) content = note_w;
        if ( list_w > content ) content = list_w;
        body_w = dlg_body_width ( title, content, labels, n_buttons );
    }

    const int st = dlg_begin ( id, title, open, body_w, NULL, NULL );
    if ( st == MZDISK_DLG_BEGIN_NONE ) return MZDISK_DLG_LOSS_PENDING;
    if ( st == MZDISK_DLG_BEGIN_LOST ) return MZDISK_DLG_LOSS_CANCEL;

    const bool appearing = ImGui::IsWindowAppearing ();
    if ( text && text[0] ) mzdisk_dlg_text_wrapped ( text );
    dlg_list ( "##dlg_loss_list", items, details, item_count, body_w, UI_COL_TEXT_SECONDARY,
               floorf ( ui_px ( MZDISK_DLG_LIST_GROUP_GAP ) ) );
    if ( note && note[0] ) {
        /* stejný odstup pod seznamem jako nad ním */
        if ( item_count > 0 ) ImGui::SetCursorPosY ( ImGui::GetCursorPosY () + ui_px ( UI_ROW_GAP ) );
        mzdisk_dlg_text_wrapped ( note );
    }

    ui_dialog_footer_set_next_fit_width ( body_w );
    ui_dialog_footer_begin ( NULL, labels, n_buttons );
    bool do_cancel = ui_dialog_footer_button ( l_cancel, UI_BUTTON_DEFAULT );
    ImGui::SetItemDefaultFocus ();
    ImGui::SetNavCursorVisible ( true );
    const bool do_copy = ui_dialog_footer_button ( l_copy, UI_BUTTON_DEFAULT );
    bool do_move = false;
    /* bez Move: Enter, který nic neaktivoval, je Cancel (ID, které fokus nikdy nemá) */
    ImGuiID move_id = ImGui::GetID ( "##dlg_loss_no_move" );
    if ( allow_move ) {
        do_move = ui_dialog_footer_button_ex ( l_move, UI_BUTTON_DANGER, false );
        move_id = ImGui::GetItemID ();
    }
    ui_dialog_footer_end ();

    if ( dlg_esc () ) do_cancel = true;
    if ( dlg_enter_cancels ( appearing, move_id ) ) do_cancel = true;

    int result = MZDISK_DLG_LOSS_PENDING;
    if ( do_cancel ) result = MZDISK_DLG_LOSS_CANCEL;
    else if ( do_copy ) result = MZDISK_DLG_LOSS_COPY;
    else if ( do_move ) result = MZDISK_DLG_LOSS_MOVE;
    dlg_end ( result != MZDISK_DLG_LOSS_PENDING );
    if ( result != MZDISK_DLG_LOSS_PENDING ) *open = false;
    return result;
}


int mzdisk_dlg_file_changed ( const char *id, bool *open, const char *name, bool other_window )
{
    if ( !id || !open ) return MZDISK_DLG_CHANGED_PENDING;
    const char *title = _ ( "File changed on disk" );
    const char *reason = _ ( mzdisk_dlg_file_changed_reason () );
    const char *shown_name = name ? name : "";
    const char *note = _ ( "Overwriting it discards those changes." );
    const char *other = other_window ? _ ( "The file is also open in another window." ) : NULL;
    const char *l_cancel = _L ( "Cancel" );
    const char *l_save_as = _L ( "Save As..." );
    const char *l_overwrite = _L ( "Overwrite" );
    const char *labels[3] = { l_cancel, l_save_as, l_overwrite };

    float body_w = 0.0f;
    if ( *open ) {
        const char *texts[3] = { reason, other, note };
        float content = dlg_mono_w ( shown_name );
        for ( int i = 0; i < 3; i++ ) {
            const float w = dlg_wrap_text ( texts[i], ui_px ( UI_CONFIRM_WRAP ), false );
            if ( w > content ) content = w;
        }
        body_w = dlg_body_width ( title, content, labels, 3 );
    }

    const int st = dlg_begin ( id, title, open, body_w, NULL, NULL );
    if ( st == MZDISK_DLG_BEGIN_NONE ) return MZDISK_DLG_CHANGED_PENDING;
    if ( st == MZDISK_DLG_BEGIN_LOST ) return MZDISK_DLG_CHANGED_CANCEL;

    const bool appearing = ImGui::IsWindowAppearing ();
    mzdisk_dlg_text_wrapped ( reason );
    {
        UiMonoFontScope mono;
        ImGui::TextUnformatted ( shown_name );
    }
    if ( other ) mzdisk_dlg_text_wrapped ( other );
    mzdisk_dlg_text_wrapped ( note );

    ui_dialog_footer_set_next_fit_width ( body_w );
    ui_dialog_footer_begin ( NULL, labels, 3 );
    bool do_cancel = ui_dialog_footer_button ( l_cancel, UI_BUTTON_DEFAULT );
    ImGui::SetItemDefaultFocus ();
    ImGui::SetNavCursorVisible ( true );
    const bool do_save_as = ui_dialog_footer_button ( l_save_as, UI_BUTTON_DEFAULT );
    /* leží na místě potvrzovacího tlačítka seznamu při ukončení: druhý klik dvojkliku ho nesmí potvrdit */
    ImGui::BeginDisabled ( dlg_guard_active () );
    const bool do_overwrite = ui_dialog_footer_button_ex ( l_overwrite, UI_BUTTON_DANGER, false );
    const ImGuiID overwrite_id = ImGui::GetItemID ();
    ImGui::EndDisabled ();
    ui_dialog_footer_end ();

    if ( dlg_esc () ) do_cancel = true;
    if ( dlg_enter_cancels ( appearing, overwrite_id ) ) do_cancel = true;

    int result = MZDISK_DLG_CHANGED_PENDING;
    if ( do_cancel ) result = MZDISK_DLG_CHANGED_CANCEL;
    else if ( do_save_as ) result = MZDISK_DLG_CHANGED_SAVE_AS;
    else if ( do_overwrite ) result = MZDISK_DLG_CHANGED_OVERWRITE;
    dlg_end ( result != MZDISK_DLG_CHANGED_PENDING );
    if ( result != MZDISK_DLG_CHANGED_PENDING ) *open = false;
    return result;
}


int mzdisk_dlg_file_exists ( const char *id, bool *open, const char *name, const char *rename_note,
                             bool *apply_all )
{
    return mzdisk_dlg_file_exists_ex ( id, open, name, rename_note, apply_all, NULL, NULL, true );
}


int mzdisk_dlg_file_exists_ex ( const char *id, bool *open, const char *name, const char *rename_note,
                                bool *apply_all, const char *rename_label, const char *overwrite_label,
                                bool allow_overwrite )
{
    if ( !id || !open || !apply_all ) return MZDISK_DLG_DUP_PENDING;
    const char *title = _ ( "File already exists" );
    const char *l_cancel = _L ( "Cancel" );
    const char *l_skip = _L ( "Skip" );
    const char *l_rename = rename_label ? rename_label : _L ( "Rename" );
    const char *l_overwrite = overwrite_label ? overwrite_label : _L ( "Overwrite" );
    const char *l_apply = _L ( "Apply to all remaining files" );
    const char *labels[4] = { l_cancel, l_skip, l_rename, l_overwrite };
    const int n_buttons = allow_overwrite ? 4 : 3;
    const char *shown_name = name ? name : "";
    const bool has_note = rename_note && rename_note[0];

    float body_w = 0.0f;
    if ( *open ) {
        float content = dlg_mono_w ( shown_name );
        if ( has_note ) {
            float nw = dlg_small_w ( rename_note );
            if ( nw > ui_px ( UI_CONFIRM_WRAP ) ) nw = ui_px ( UI_CONFIRM_WRAP );
            if ( nw > content ) content = nw;
        }
        const float check_w = ui_px ( UI_CHECKBOX_SIZE ) + ui_px ( UI_ROW_GAP )
                              + ceilf ( ImGui::CalcTextSize ( l_apply, NULL, true ).x );
        if ( check_w > content ) content = check_w;
        body_w = dlg_body_width ( title, content, labels, n_buttons );
    }

    bool just_opened = false;
    const int st = dlg_begin ( id, title, open, body_w, &just_opened, NULL );
    /* každý dotaz začíná s vypnutým Apply to all */
    if ( just_opened ) *apply_all = false;
    if ( st == MZDISK_DLG_BEGIN_NONE ) return MZDISK_DLG_DUP_PENDING;
    if ( st == MZDISK_DLG_BEGIN_LOST ) return MZDISK_DLG_DUP_CANCEL;

    const bool appearing = ImGui::IsWindowAppearing ();
    if ( ui_form_begin ( "dlg_exists", NULL, 0 ) ) {
        ui_form_row_wide ();
        {
            UiMonoFontScope mono;
            ImGui::TextUnformatted ( shown_name );
        }
        if ( has_note ) ui_form_hint_wide ( rename_note );
        ui_form_row_wide ();
        (void) ui_checkbox ( l_apply, apply_all );
        ui_form_end ();
    }

    ui_dialog_footer_set_next_fit_width ( body_w );
    ui_dialog_footer_begin ( NULL, labels, n_buttons );
    bool do_cancel = ui_dialog_footer_button ( l_cancel, UI_BUTTON_DEFAULT );
    ImGui::SetItemDefaultFocus ();
    ImGui::SetNavCursorVisible ( true );
    const bool do_skip = ui_dialog_footer_button ( l_skip, UI_BUTTON_DEFAULT );
    const bool do_rename = ui_dialog_footer_button ( l_rename, UI_BUTTON_DEFAULT );
    bool do_overwrite = false;
    /* bez Overwrite: Enter, který nic neaktivoval, je Cancel (ID, které fokus nikdy nemá) */
    ImGuiID overwrite_id = ImGui::GetID ( "##dlg_exists_no_overwrite" );
    if ( allow_overwrite ) {
        do_overwrite = ui_dialog_footer_button_ex ( l_overwrite, UI_BUTTON_DANGER, false );
        overwrite_id = ImGui::GetItemID ();
    }
    ui_dialog_footer_end ();

    if ( dlg_esc () ) do_cancel = true;
    if ( dlg_enter_cancels ( appearing, overwrite_id ) ) do_cancel = true;

    int result = MZDISK_DLG_DUP_PENDING;
    if ( do_cancel ) {
        result = MZDISK_DLG_DUP_CANCEL;
    } else if ( do_skip ) {
        result = MZDISK_DLG_DUP_SKIP;
    } else if ( do_rename ) {
        result = MZDISK_DLG_DUP_RENAME;
    } else if ( do_overwrite ) {
        result = MZDISK_DLG_DUP_OVERWRITE;
    }
    dlg_end ( result != MZDISK_DLG_DUP_PENDING );
    if ( result != MZDISK_DLG_DUP_PENDING ) *open = false;
    return result;
}


int mzdisk_dlg_error ( const char *id, st_MZDISK_ERROR_DIALOG *e )
{
    if ( !id || !e ) return -1;
    const char *title = e->title_msgid ? _ ( e->title_msgid ) : "";
    const char *l_ok = _L ( "OK##dlg_error_ok" );
    const char *labels[1] = { l_ok };

    st_MZDISK_DLG_ROW rows[2];
    int row_count = 0;
    if ( e->file[0] ) {
        rows[row_count].label = _ ( "File" );
        rows[row_count].value = e->file;
        rows[row_count].mono = true;
        row_count++;
    }
    rows[row_count].label = _ ( "Reason" );
    rows[row_count].value = e->reason_msgid ? _ ( e->reason_msgid ) : e->reason_text;
    rows[row_count].mono = false;
    row_count++;
    const char *note = e->note_msgid ? _ ( e->note_msgid ) : NULL;

    float body_w = 0.0f, values_need = 0.0f;
    if ( e->open ) {
        float content = dlg_rows_width ( rows, row_count, &values_need );
        if ( note ) {
            float nw = dlg_small_w ( note );
            if ( nw > ui_px ( UI_CONFIRM_WRAP ) ) nw = ui_px ( UI_CONFIRM_WRAP );
            if ( nw > content ) content = nw;
        }
        body_w = dlg_body_width ( title, content, labels, 1 );
    }

    const int st = dlg_begin ( id, title, &e->open, body_w, NULL, NULL );
    if ( st == MZDISK_DLG_BEGIN_NONE ) return -1;
    if ( st == MZDISK_DLG_BEGIN_LOST ) {
        /* chyba bez volby se nezahazuje: modál se ukáže znovu, až bude moct (dlg_begin() ho otevře nebo zavře) */
        e->open = true;
        return -1;
    }

    dlg_rows ( "dlg_error_rows", rows, row_count, values_need );
    if ( note ) {
        ImGui::PushFont ( NULL, UI_FONT_SMALL );
        ImGui::PushStyleColor ( ImGuiCol_Text, UI_COL_TEXT_SECONDARY );
        ImGui::PushTextWrapPos ( ImGui::GetCursorPosX () + body_w );
        ImGui::TextUnformatted ( note );
        ImGui::PopTextWrapPos ();
        ImGui::PopStyleColor ();
        ImGui::PopFont ();
    }

    ui_dialog_footer_set_next_fit_width ( body_w );
    ui_dialog_footer_begin ( NULL, labels, 1 );
    bool do_ok = ui_dialog_footer_button ( l_ok, UI_BUTTON_PRIMARY );
    ImGui::SetItemDefaultFocus ();
    ui_dialog_footer_end ();
    /* zpráva bez volby: Esc zavírá jako OK */
    if ( dlg_esc () ) do_ok = true;

    dlg_end ( do_ok );
    if ( !do_ok ) return -1;
    mzdisk_dlg_error_clear ( e );
    return 1;
}


int mzdisk_dlg_unsaved ( const char *id, bool *open, const char *title, const char *text,
                         const char *const *items, const char *const *item_errors, int item_count,
                         const char *discard_label, const char *save_label, const char *error )
{
    if ( !id || !open || !title || !discard_label || !save_label ) return MZDISK_DLG_UNSAVED_PENDING;
    if ( !items ) item_count = 0;
    const char *l_cancel = _L ( "Cancel" );
    const char *labels[3] = { l_cancel, discard_label, save_label };

    float body_w = 0.0f;
    if ( *open ) {
        float content = dlg_wrap_text ( text, ui_px ( UI_CONFIRM_WRAP ), false );
        const float list_w = dlg_list_width ( items, item_errors, item_count );
        if ( list_w > content ) content = list_w;
        body_w = dlg_body_width ( title, content, labels, 3 );
    }

    const int st = dlg_begin ( id, title, open, body_w, NULL, NULL );
    if ( st == MZDISK_DLG_BEGIN_NONE ) return MZDISK_DLG_UNSAVED_PENDING;
    if ( st == MZDISK_DLG_BEGIN_LOST ) return MZDISK_DLG_UNSAVED_CANCEL;

    if ( text && text[0] ) mzdisk_dlg_text_wrapped ( text );
    dlg_list ( "##dlg_unsaved_list", items, item_errors, item_count, body_w );

    ui_dialog_footer_set_next_fit_width ( body_w );
    ui_dialog_footer_begin_error ( error, labels, 3 );
    bool do_cancel = ui_dialog_footer_button ( l_cancel, UI_BUTTON_DEFAULT );
    const bool do_discard = ui_dialog_footer_button_ex ( discard_label, UI_BUTTON_DANGER, false );
    const bool do_save = ui_dialog_footer_button ( save_label, UI_BUTTON_PRIMARY );
    /* výchozí fokus má Save (jediné tlačítko s Enterem), ne Cancel */
    ImGui::SetItemDefaultFocus ();
    ui_dialog_footer_end ();
    if ( dlg_esc () ) do_cancel = true;

    int result = MZDISK_DLG_UNSAVED_PENDING;
    if ( do_cancel ) {
        result = MZDISK_DLG_UNSAVED_CANCEL;
    } else if ( do_discard ) {
        result = MZDISK_DLG_UNSAVED_DISCARD;
    } else if ( do_save ) {
        result = MZDISK_DLG_UNSAVED_SAVE;
    }
    const bool close = ( result == MZDISK_DLG_UNSAVED_CANCEL || result == MZDISK_DLG_UNSAVED_DISCARD );
    /* Save modál nezavírá (zavře ho volající po úspěšném uložení), klávesu ale vyřídil */
    if ( result == MZDISK_DLG_UNSAVED_SAVE ) ui_modal_consume_keys ();
    dlg_end ( close );
    if ( close ) *open = false;
    return result;
}


bool mzdisk_dlg_form_begin ( const char *id, bool *open, const char *title, const char *const *labels,
                             int label_count, float control_need_px )
{
    IM_ASSERT ( !s_form.active && "mzdisk_dlg_form_begin: forms do not nest" );
    if ( !id || !open || !title || s_form.active ) return false;
    if ( !labels ) label_count = 0;

    float body_w = 0.0f;
    if ( *open ) {
        /* řada Cancel + OK; skutečný popisek OK zná až end, ten případnou větší šířku uloží pro další snímek */
        const char *footer[2] = { _L ( "Cancel" ), _L ( "OK##dlg_form_ok" ) };
        const float form_w = ui_px ( ui_form_fit_window_width ( 0.0f, labels, label_count, control_need_px )
                                     - 2.0f * UI_WINDOW_PAD );
        body_w = dlg_body_width ( title, form_w, footer, 2 );
    }

    ImGuiID pid = 0;
    char name[MZDISK_DLG_NAME_MAX];
    dlg_popup_name ( name, title, id );
    const float extra = s_dlg_store.GetFloat ( ImGui::GetCurrentWindow ()->GetID ( name ) + 1, 0.0f );
    if ( extra > body_w && *open ) body_w = extra;

    bool just_opened = false;
    const int st = dlg_begin ( id, title, open, body_w, &just_opened, &pid );
    /* nově otevřený formulář nemá nad sebou popup z minulého otevření */
    if ( just_opened ) s_dlg_store.SetBool ( pid + 2, false );
    if ( st != MZDISK_DLG_BEGIN_OPEN ) return false;

    const bool appearing = ImGui::IsWindowAppearing ();
    if ( control_need_px > 0.0f ) ui_form_set_next_control_need ( control_need_px );
    if ( !ui_form_begin ( id, labels, label_count ) ) {
        dlg_end ( false );
        return false;
    }
    s_form.active = true;
    s_form.open = open;
    s_form.appearing = appearing;
    s_form.pid = pid;
    s_form.body_w = body_w;
    return true;
}


/**
 * @brief Esc formulářového modálu: ruší, jen když ho nevyřizuje aktivní prvek ani popup nad formulářem.
 *
 * Popup nad formulářem (rozbalené combo): Esc ho zavře už v NavUpdateCancelRequest() na začátku
 * snímku a klávesu si nepřivlastní, takže tentýž Esc by zrušil i formulář. Proto Esc neruší,
 * když byl popup nad formulářem otevřený na konci minulého snímku nebo je otevřený teď.
 *
 * @return true = Esc má formulář zrušit.
 * @pre Uvnitř rozpracovaného formuláře (s_form.active), po patičce.
 * @note Vedlejší efekt: uloží stav popupu nad formulářem pro příští snímek (s_dlg_store).
 */
static bool dlg_form_esc_cancels ( void )
{
    const bool popup_above = ImGui::IsPopupOpen ( (ImGuiID) 0, ImGuiPopupFlags_AnyPopupId );
    const bool popup_above_prev = s_dlg_store.GetBool ( s_form.pid + 2, false );
    s_dlg_store.SetBool ( s_form.pid + 2, popup_above );
    return dlg_esc () && !ImGui::IsAnyItemActive () && !popup_above
           && !popup_above_prev;
}


/**
 * @brief Zavře rozpracovaný formulář vrstvy podle výsledku a vynuluje jeho stav.
 *
 * @param result 1 = potvrzeno, 0 = zrušeno, -1 = čeká (modál zůstává).
 * @return @p result.
 * @pre Uvnitř rozpracovaného formuláře (s_form.active), po patičce.
 * @post s_form.active == false; při 0 nebo 1 je popup zavřený a `*open == false`.
 */
static int dlg_form_finish ( int result )
{
    bool *open = s_form.open;
    s_form.active = false;
    s_form.open = NULL;
    dlg_end ( result != -1 );
    if ( result != -1 && open ) *open = false;
    return result;
}


int mzdisk_dlg_form_end_danger ( const char *error, const char *warning, const char *ok_label, bool ok_enabled )
{
    IM_ASSERT ( s_form.active && "mzdisk_dlg_form_end_danger: no open form" );
    if ( !s_form.active ) return -1;
    ui_form_end ();

    const char *l_cancel = _L ( "Cancel" );
    const char *l_ok = ok_label ? ok_label : _L ( "OK##dlg_form_ok" );
    const char *labels[2] = { l_cancel, l_ok };
    const float need = dlg_footer_need ( labels, 2, s_form.body_w );
    if ( need > s_form.body_w ) s_dlg_store.SetFloat ( s_form.pid + 1, need );

    st_UI_FOOTER_MESSAGE msg[2];
    msg[0].text = error;
    msg[0].tone = UI_FOOTER_TONE_ERROR;
    msg[1].text = warning;
    msg[1].tone = UI_FOOTER_TONE_ERROR;
    ui_dialog_footer_set_next_fit_width ( s_form.body_w );
    ui_dialog_footer_begin_messages ( msg, 2, labels, 2 );
    bool do_cancel = ui_dialog_footer_button ( l_cancel, UI_BUTTON_DEFAULT );
    /* Cancel má výchozí fokus navigace a ten je vidět i po otevření myší: uživatel vidí, kam jde Enter */
    ImGui::SetItemDefaultFocus ();
    ImGui::SetNavCursorVisible ( true );
    ImGui::BeginDisabled ( !ok_enabled );
    bool do_ok = ui_dialog_footer_button_ex ( l_ok, UI_BUTTON_DANGER, false );
    const ImGuiID action_id = ImGui::GetItemID ();
    ImGui::EndDisabled ();
    ui_dialog_footer_end ();
    if ( !ok_enabled ) do_ok = false;

    /* Enter, kterým uživatel dokončil pole formuláře (stepper, hex pole), modál nezruší */
    const bool field_enter = ImGui::IsAnyItemActive () || GImGui->ActiveIdPreviousFrame != 0;
    if ( !do_ok && !field_enter && dlg_enter_cancels ( s_form.appearing, action_id ) ) do_cancel = true;
    const bool esc = dlg_form_esc_cancels ();
    if ( !do_ok && esc ) do_cancel = true;

    return dlg_form_finish ( do_cancel ? 0 : ( do_ok ? 1 : -1 ) );
}


int mzdisk_dlg_form_end ( const char *error, const char *ok_label, bool ok_enabled, bool submit )
{
    IM_ASSERT ( s_form.active && "mzdisk_dlg_form_end: no open form" );
    if ( !s_form.active ) return -1;
    ui_form_end ();

    const char *l_cancel = _L ( "Cancel" );
    const char *l_ok = ok_label ? ok_label : _L ( "OK##dlg_form_ok" );
    const char *labels[2] = { l_cancel, l_ok };
    /* širší řada tlačítek, než s jakou počítal begin: šířka těla od příštího snímku */
    const float need = dlg_footer_need ( labels, 2, s_form.body_w );
    if ( need > s_form.body_w ) s_dlg_store.SetFloat ( s_form.pid + 1, need );

    ui_dialog_footer_set_next_fit_width ( s_form.body_w );
    ui_dialog_footer_begin_error ( error, labels, 2 );
    bool do_cancel = ui_dialog_footer_button ( l_cancel, UI_BUTTON_DEFAULT );
    ImGui::BeginDisabled ( !ok_enabled );
    bool do_ok = ui_dialog_footer_button ( l_ok, UI_BUTTON_PRIMARY );
    ImGui::EndDisabled ();
    ui_dialog_footer_end ();

    /* Enter v poli formuláře (ne ze snímku otevření) potvrdí jako OK */
    if ( submit && ok_enabled && !s_form.appearing ) do_ok = true;
    if ( !ok_enabled ) do_ok = false;
    /* Esc ruší, jen když ho nevyřizuje aktivní prvek ani popup nad formulářem */
    const bool esc = dlg_form_esc_cancels ();
    if ( !do_ok && esc ) do_cancel = true;

    return dlg_form_finish ( do_cancel ? 0 : ( do_ok ? 1 : -1 ) );
}


int mzdisk_dlg_form_end_close ( void )
{
    IM_ASSERT ( s_form.active && "mzdisk_dlg_form_end_close: no open form" );
    if ( !s_form.active ) return -1;
    ui_form_end ();

    const char *l_close = _L ( "Close" );
    ui_dialog_footer_set_next_fit_width ( s_form.body_w );
    ui_dialog_footer_begin ( NULL, &l_close, 1 );
    bool do_close = ui_dialog_footer_button ( l_close, UI_BUTTON_PRIMARY );
    /* výchozí fokus navigace: jinak by ho dostal první prvek těla a Enter by spustil ten */
    ImGui::SetItemDefaultFocus ();
    ui_dialog_footer_end ();
    if ( dlg_form_esc_cancels () ) do_close = true;
    return dlg_form_finish ( do_close ? 0 : -1 );
}


int mzdisk_dlg_rename ( const char *id, bool *open, const char *current, const char *new_label, char *buf,
                        int buf_size, const char *error )
{
    if ( !id || !open || !new_label || !buf || buf_size <= 0 ) return -1;
    const bool was_open = *open;
    const char *labels[2] = { _ ( "Current name" ), new_label };
    const char *cur = current ? current : "";

    float field_w = ui_px ( MZDISK_DLG_RENAME_FIELD_W );
    const float cur_w = ceilf ( dlg_mono_w ( cur ) ) + 2.0f * ui_px ( UI_CONTROL_PAD_X );
    if ( cur_w > field_w ) field_w = cur_w;

    if ( !mzdisk_dlg_form_begin ( id, open, _ ( "Rename" ), labels, 2, field_w ) ) {
        /* popup zavřel někdo jiný (begin nastavil *open = false): jako Cancel */
        return ( was_open && !*open ) ? 0 : -1;
    }
    const bool appearing = s_form.appearing;

    ui_form_row ( labels[0] );
    ImGui::PushStyleColor ( ImGuiCol_Text, UI_COL_TEXT_SECONDARY );
    {
        UiMonoFontScope mono;
        ImGui::TextUnformatted ( cur );
    }
    ImGui::PopStyleColor ();

    ui_form_row ( labels[1] );
    bool submit = false;
    {
        UiMonoFontScope mono;
        /* při otevření pole s fokusem a celým textem označeným */
        if ( appearing ) ImGui::SetKeyboardFocusHere ();
        submit = ImGui::InputText ( "##dlg_rename_new", buf, (size_t) buf_size,
                                    ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll );
    }

    const bool has_error = error && error[0];
    const bool ok_enabled = buf[0] != '\0' && !has_error;
    return mzdisk_dlg_form_end ( error, _L ( "OK##dlg_rename_ok" ), ok_enabled, submit );
}


void mzdisk_dlg_place_next_window ( int *frames, float top_frac )
{
    /* uvnitř snímku má ImGui vždy současné okno (mimo Begin() záložní okno "Debug") a to má kořen */
    ImGuiWindow *window = ImGui::GetCurrentWindow ();
    IM_ASSERT ( window && window->RootWindow && "mzdisk_dlg_place_next_window: no current window" );
    const ImGuiWindow *root = window->RootWindow;
    const ImVec2 pos ( root->Pos.x + root->Size.x * 0.5f, root->Pos.y + root->Size.y * top_frac );
    ImGuiCond cond = ImGuiCond_Appearing;
    if ( frames && *frames > 0 ) {
        cond = ImGuiCond_Always;
        ( *frames )--;
    }
    ImGui::SetNextWindowPos ( pos, cond, ImVec2 ( 0.5f, 0.0f ) );
}
