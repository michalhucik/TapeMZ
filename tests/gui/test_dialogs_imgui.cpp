/**
 * @file test_dialogs_imgui.cpp
 * @brief Headless testy render vrstvy dialogů (dialogs_imgui.cpp): klávesy, poloha a fronta modálů.
 *
 * Testy běží bez okna a bez rendereru (kontext ImGui v paměti, vzor
 * test_uikit.cpp). Každý snímek kreslí okno "caller" na (600, 200)
 * velikosti 400x300 a v něm testovaný modál; klávesa se stiskne před
 * snímkem a uvolní po něm (io.AddKeyEvent), navigace klávesnicí je
 * zapnutá jako v aplikaci. Klávesa přichází až po třech snímcích od
 * otevření (Enter ze snímku otevření se nepočítá).
 */

#include <math.h>
#include <string.h>

#include "test_framework.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "uikit/ui_fonts.h"
#include "uikit/ui_form.h"
#include "uikit/ui_scale.h"
#include "uikit/ui_table_tool.h"
#include "uikit/ui_tokens.h"

#include "dialogs/dialogs.h"
#include "dialogs/dialogs_imgui.h"
#include "uikit/i18n.h"

#ifndef TAPEMZ_TEST_FONTS
#error "TAPEMZ_TEST_FONTS musí určit adresář písem zakončený lomítkem"
#endif


/** @brief Počet snímků bez klávesy po otevření modálu (Enter ze snímku otevření se nepočítá). */
#define TEST_SETTLE_FRAMES 3

/** @brief Počet snímků, po kterých je destruktivní tlačítko dotazu na změněný soubor už určitě dostupné (přes 0,5 s). */
#define TEST_GUARD_FRAMES 40


/**
 * @brief Vytvoří headless kontext ImGui jako aplikace: písma uikit, měřítko 1,0, navigace klávesnicí.
 * @return Nový kontext (aktuální); testy ho drží v st_TEST_CTX, který ho zruší.
 */
static ImGuiContext *ctx_create ( void )
{
    ImGuiContext *ctx = ImGui::CreateContext ();
    ImGuiIO &io = ImGui::GetIO ();
    io.DisplaySize = ImVec2 ( 1280.0f, 720.0f );
    io.IniFilename = NULL;
    io.ConfigMacOSXBehaviors = false;    /* na macOS by ImGui prohodila Ctrl a Cmd */
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    (void) ui_fonts_load ( io.Fonts, TAPEMZ_TEST_FONTS );
    ui_scale_set_monitor ( 1.0f );
    ui_scale_set_user_percent ( 100 );
    ui_scale_apply_to_imgui ();
    /* bez rendereru atlas sestaví test (backend s texturami tu není) */
    unsigned char *pixels = NULL;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32 ( &pixels, &w, &h );
    return ctx;
}


/**
 * @brief Headless kontext ImGui testu s úklidem i při selhání assertu.
 *
 * Konstruktor vytvoří kontext přes ctx_create(), destruktor ho zruší,
 * pokud to už neudělal test voláním destroy(). Testy, které čtou stav
 * kontextu a assertují až po destroy(), tak při dřívějším selhání
 * (návrat z TEST_ASSERT) kontext neponechají.
 *
 * @invariant ctx == NULL právě po destroy().
 */
struct st_TEST_CTX {
    ImGuiContext *ctx; /**< Kontext z ctx_create(); NULL = už zrušený. */

    /** @brief Vytvoří kontext (stane se aktuálním). */
    st_TEST_CTX () : ctx ( ctx_create () ) {}

    /** @brief Zruší kontext, pokud ještě existuje. */
    ~st_TEST_CTX () { destroy (); }

    /** @brief Zruší kontext; opakované volání nic nedělá. */
    void destroy ( void )
    {
        if ( ctx ) {
            ImGui::DestroyContext ( ctx );
            ctx = NULL;
        }
    }

    st_TEST_CTX ( const st_TEST_CTX & ) = delete;
    st_TEST_CTX &operator= ( const st_TEST_CTX & ) = delete;
};


/** @brief Délka snímku v s, kterou dostane ImGui (io.DeltaTime); mění ji jen test prodlevy. */
static float s_frame_dt = 1.0f / 60.0f;


/**
 * @brief Jeden snímek bez okna volajícího: stisk klávesy, NewFrame, tělo, Render, uvolnění klávesy.
 * @param key  Klávesa stisknutá v tomto snímku; ImGuiKey_None = žádná.
 * @param body Tělo snímku (kreslí si okna samo).
 */
template <typename F> static void run_frame_raw ( ImGuiKey key, F body )
{
    ImGuiIO &io = ImGui::GetIO ();
    io.DeltaTime = s_frame_dt;
    if ( key != ImGuiKey_None ) io.AddKeyEvent ( key, true );
    ImGui::NewFrame ();
    body ();
    ImGui::Render ();
    if ( key != ImGuiKey_None ) io.AddKeyEvent ( key, false );
}


/**
 * @brief Jeden snímek s oknem "caller" na (600, 200) velikosti 400x300, ve kterém se volá modál.
 * @param key  Klávesa stisknutá v tomto snímku; ImGuiKey_None = žádná.
 * @param body Volání dialogu uvnitř okna volajícího.
 */
template <typename F> static void run_frame ( ImGuiKey key, F body )
{
    run_frame_raw ( key, [&] () {
        ImGui::SetNextWindowPos ( ImVec2 ( 600.0f, 200.0f ) );
        ImGui::SetNextWindowSize ( ImVec2 ( 400.0f, 300.0f ) );
        ImGui::Begin ( "caller", NULL, ImGuiWindowFlags_NoSavedSettings );
        body ();
        ImGui::End ();
    } );
}


/**
 * @brief Zadání destruktivního potvrzení Format File Area (buňka A).
 * @param destructive true = DANGER bez Enteru, false = PRIMARY s Enterem.
 * @return Zadání (řetězce jsou literály).
 */
static st_MZDISK_DLG_CONFIRM confirm_spec ( bool destructive )
{
    st_MZDISK_DLG_CONFIRM c;
    memset ( &c, 0, sizeof ( c ) );
    c.title = "Format File Area";
    c.text = "This will erase the entire CP/M directory. All files will become inaccessible. "
             "System tracks will be preserved.";
    c.warning = destructive ? "WARNING: This operation cannot be undone!" : NULL;
    c.warning_tone = UI_FOOTER_TONE_ERROR;
    c.confirm_label = "Format##test_format";
    c.destructive = destructive;
    return c;
}


/** @brief Destruktivní potvrzení: Enter = Cancel (0), nikdy 1, modál se zavře. */
static int test_dlg_confirm_destructive_enter_cancels ( void )
{
    st_TEST_CTX ctx;
    const st_MZDISK_DLG_CONFIRM c = confirm_spec ( true );
    bool open = true;
    int r = -1;
    bool confirmed = false;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_confirm ( "fmt", &open, &c ); } );
        if ( r == 1 ) confirmed = true;
    }
    TEST_ASSERT_EQ_INT ( r, -1 );
    TEST_ASSERT ( open, "modál čeká" );
    run_frame ( ImGuiKey_Enter, [&] () { r = mzdisk_dlg_confirm ( "fmt", &open, &c ); } );
    if ( r == 1 ) confirmed = true;
    const int r_enter = r;
    run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_confirm ( "fmt", &open, &c ); } );
    if ( r == 1 ) confirmed = true;
    const bool modal_left = ImGui::GetTopMostPopupModal () != NULL;
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r_enter, 0 );
    TEST_ASSERT ( !confirmed, "Enter nesmí potvrdit destruktivní akci" );
    TEST_ASSERT ( !open, "open == false po Cancel" );
    TEST_ASSERT ( !modal_left, "modál zavřený" );
    return 0;
}


/** @brief Nedestruktivní potvrzení: Enter potvrdí (1). */
static int test_dlg_confirm_safe_enter_confirms ( void )
{
    st_TEST_CTX ctx;
    const st_MZDISK_DLG_CONFIRM c = confirm_spec ( false );
    bool open = true;
    int r = -1;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_confirm ( "safe", &open, &c ); } );
    }
    TEST_ASSERT_EQ_INT ( r, -1 );
    run_frame ( ImGuiKey_Enter, [&] () { r = mzdisk_dlg_confirm ( "safe", &open, &c ); } );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r, 1 );
    TEST_ASSERT ( !open, "open == false po potvrzení" );
    return 0;
}


/** @brief Esc v potvrzení = Cancel (0). */
static int test_dlg_confirm_esc_cancels ( void )
{
    st_TEST_CTX ctx;
    const st_MZDISK_DLG_CONFIRM c = confirm_spec ( false );
    bool open = true;
    int r = -1;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_confirm ( "esc", &open, &c ); } );
    }
    run_frame ( ImGuiKey_Escape, [&] () { r = mzdisk_dlg_confirm ( "esc", &open, &c ); } );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r, 0 );
    TEST_ASSERT ( !open, "open == false po Esc" );
    return 0;
}


/** @brief Esc, který potvrzení otevřel, ho nezavře; až další stisk. */
static int test_dlg_confirm_opened_by_esc_stays ( void )
{
    st_TEST_CTX ctx;
    const st_MZDISK_DLG_CONFIRM c = confirm_spec ( false );
    bool open = false;
    int r = -1;
    run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_confirm ( "esc", &open, &c ); } );
    run_frame ( ImGuiKey_Escape, [&] () {
        if ( ImGui::IsKeyPressed ( ImGuiKey_Escape, false ) ) open = true;
        r = mzdisk_dlg_confirm ( "esc", &open, &c );
    } );
    const bool stays = open && r == -1;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_confirm ( "esc", &open, &c ); } );
    }
    const bool still = open && r == -1 && ImGui::GetTopMostPopupModal () != NULL;
    run_frame ( ImGuiKey_Escape, [&] () { r = mzdisk_dlg_confirm ( "esc", &open, &c ); } );
    ctx.destroy ();
    TEST_ASSERT ( stays && still, "the question stays open" );
    TEST_ASSERT ( r == 0 && !open, "the next Esc cancels" );
    return 0;
}


/** @brief Seznamový modál Delete (buňka F): Enter = Cancel (0). */
static int test_dlg_list_enter_cancels ( void )
{
    st_TEST_CTX ctx;
    const char *items[12] = { "CMT.COM (user 0)", "DEFKEY.COM (user 0)", "FORMAT.COM (user 0)",
                              "KEYB.COM (user 0)", "ARC.COM (user 0)", "TIME.COM (user 0)",
                              "MLOAD.COM (user 0)", "MSAVE.COM (user 0)", "PIP.COM (user 0)",
                              "STAT.COM (user 0)", "SUBMIT.COM (user 0)", "XSUB.COM (user 0)" };
    bool open = true;
    int r = -1;
    bool confirmed = false;
    auto body = [&] () {
        r = mzdisk_dlg_confirm_list ( "del", &open, "Delete 12 files?", items, 12, "Delete##test_del" );
        if ( r == 1 ) confirmed = true;
    };
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame ( ImGuiKey_None, body );
    TEST_ASSERT_EQ_INT ( r, -1 );
    run_frame ( ImGuiKey_Enter, body );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r, 0 );
    TEST_ASSERT ( !confirmed, "Enter nesmí potvrdit Delete" );
    TEST_ASSERT ( !open, "open == false" );
    return 0;
}


/**
 * @brief Otevře dotaz ztráty při přesunu, pošle klávesu a vrátí výsledek.
 * @param allow_move Nabídnout Move anyway.
 * @param right      Kolikrát šipka vpravo před klávesou (0 = fokus zůstane na Cancel).
 * @param key        Klávesa.
 * @param[out] size_y Výška seznamu, -1 = seznam není.
 */
static int move_loss_case ( bool allow_move, int right, ImGuiKey key, float *size_y )
{
    st_TEST_CTX ctx;
    const char *items[2] = { "LOADER", "SCREEN" };
    const char *details[2] = { "bytes 12h and 13h, comment, type, start address, exec address", "comment" };
    bool open = true;
    int r = MZDISK_DLG_LOSS_PENDING;
    auto body = [&] () {
        r = mzdisk_dlg_move_loss ( "loss", &open, "The target cannot store these file details:", allow_move ? items : NULL,
                                   allow_move ? details : NULL, allow_move ? 2 : 0, "Note.", allow_move );
    };
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame ( ImGuiKey_None, body );
    *size_y = -1.0f;
    for ( ImGuiWindow *w : GImGui->Windows ) {
        if ( ( w->Flags & ImGuiWindowFlags_ChildWindow ) && strstr ( w->Name, "##dlg_loss_list" ) ) *size_y = w->Size.y;
    }
    for ( int i = 0; i < right && r == MZDISK_DLG_LOSS_PENDING; i++ ) {
        run_frame ( ImGuiKey_RightArrow, body );
        run_frame ( ImGuiKey_None, body );
    }
    if ( r == MZDISK_DLG_LOSS_PENDING ) run_frame ( key, body );
    const bool closed = !open;
    ctx.destroy ();
    return ( r != MZDISK_DLG_LOSS_PENDING && !closed ) ? -2 : r;
}


/** @brief Dotaz ztráty při přesunu: Enter a Esc = Cancel, Move anyway jen s fokusem na něm, seznam má jméno i údaje. */
static int test_dlg_move_loss_keys ( void )
{
    float h = 0.0f, none = 0.0f;
    TEST_ASSERT_EQ_INT ( move_loss_case ( true, 0, ImGuiKey_Enter, &h ), MZDISK_DLG_LOSS_CANCEL );
    TEST_ASSERT_EQ_INT ( move_loss_case ( true, 0, ImGuiKey_Escape, &h ), MZDISK_DLG_LOSS_CANCEL );
    TEST_ASSERT_EQ_INT ( move_loss_case ( true, 1, ImGuiKey_Enter, &h ), MZDISK_DLG_LOSS_COPY );
    TEST_ASSERT_EQ_INT ( move_loss_case ( true, 2, ImGuiKey_Space, &h ), MZDISK_DLG_LOSS_MOVE );
    /* dvě jména, dva řádky údajů, okraje a mezera mezi soubory (P15: skupiny nesplývají) */
    const float tight = 2.0f * ( UI_FONT_BASE + UI_FONT_SMALL ) + 2.0f * 4.0f + 2.0f;
    TEST_ASSERT ( h >= tight + 12.0f, "gap between the files" );
    /* ze zdroje nejde mazat: jen Cancel a Copy, bez seznamu */
    TEST_ASSERT_EQ_INT ( move_loss_case ( false, 0, ImGuiKey_Enter, &none ), MZDISK_DLG_LOSS_CANCEL );
    TEST_ASSERT_EQ_INT ( move_loss_case ( false, 1, ImGuiKey_Enter, &none ), MZDISK_DLG_LOSS_COPY );
    TEST_ASSERT_EQ_INT ( move_loss_case ( false, 2, ImGuiKey_Space, &none ), MZDISK_DLG_LOSS_COPY );
    TEST_ASSERT ( none < 0.0f, "bez seznamu" );
    return 0;
}


/**
 * @brief Otevře dotaz na soubor změněný na disku, pošle klávesu a vrátí výsledek.
 * @param other_window Přidat větu o jiném okně.
 * @param right        Kolikrát šipka vpravo před klávesou (0 = fokus zůstane na Cancel).
 * @param key          Klávesa.
 * @param[out] size_y  Výška okna modálu, -1 = modál není.
 * @param settle       Počet snímků od otevření před první klávesou.
 * @return en_MZDISK_DLG_CHANGED, -2 = výsledek nechal modál otevřený.
 */
static int file_changed_case ( bool other_window, int right, ImGuiKey key, float *size_y,
                               int settle = TEST_GUARD_FRAMES )
{
    st_TEST_CTX ctx;
    bool open = true;
    int r = MZDISK_DLG_CHANGED_PENDING;
    auto body = [&] () { r = mzdisk_dlg_file_changed ( "chg", &open, "cpmsd.dsk", other_window ); };
    for ( int i = 0; i < settle; i++ ) run_frame ( ImGuiKey_None, body );
    const ImGuiWindow *w = ImGui::GetTopMostPopupModal ();
    *size_y = w ? w->Size.y : -1.0f;
    for ( int i = 0; i < right && r == MZDISK_DLG_CHANGED_PENDING; i++ ) {
        run_frame ( ImGuiKey_RightArrow, body );
        run_frame ( ImGuiKey_None, body );
    }
    if ( r == MZDISK_DLG_CHANGED_PENDING ) run_frame ( key, body );
    const bool closed = !open;
    ctx.destroy ();
    return ( r != MZDISK_DLG_CHANGED_PENDING && !closed ) ? -2 : r;
}


/** @brief Soubor změněný na disku: Enter a Esc = Cancel, Overwrite jen s fokusem na něm. */
static int test_dlg_file_changed_keys ( void )
{
    float h = 0.0f, h_other = 0.0f;
    TEST_ASSERT_EQ_INT ( file_changed_case ( false, 0, ImGuiKey_Enter, &h ), MZDISK_DLG_CHANGED_CANCEL );
    TEST_ASSERT ( h > 0.0f, "modál je otevřený" );
    TEST_ASSERT_EQ_INT ( file_changed_case ( false, 0, ImGuiKey_Escape, &h ), MZDISK_DLG_CHANGED_CANCEL );
    TEST_ASSERT_EQ_INT ( file_changed_case ( false, 1, ImGuiKey_Enter, &h ), MZDISK_DLG_CHANGED_SAVE_AS );
    TEST_ASSERT_EQ_INT ( file_changed_case ( false, 2, ImGuiKey_Space, &h ), MZDISK_DLG_CHANGED_OVERWRITE );
    TEST_ASSERT_EQ_INT ( file_changed_case ( true, 0, ImGuiKey_Enter, &h_other ), MZDISK_DLG_CHANGED_CANCEL );
    /* hned po otevření: Cancel platí, fokus se na zakázané Overwrite nedostane */
    TEST_ASSERT_EQ_INT ( file_changed_case ( false, 0, ImGuiKey_Enter, &h, TEST_SETTLE_FRAMES ), MZDISK_DLG_CHANGED_CANCEL );
    TEST_ASSERT_EQ_INT ( file_changed_case ( false, 2, ImGuiKey_Space, &h, TEST_SETTLE_FRAMES ), MZDISK_DLG_CHANGED_SAVE_AS );
    TEST_ASSERT ( h_other > h, "věta o jiném okně přidá řádek" );
    return 0;
}


/** @brief Volba při existujícím souboru (buňka B): Enter = Cancel, nikdy Overwrite. */
static int test_dlg_exists_enter_cancels ( void )
{
    st_TEST_CTX ctx;
    bool open = true;
    bool apply_all = false;
    int r = -1;
    bool overwrite = false;
    auto body = [&] () {
        r = mzdisk_dlg_file_exists ( "exists", &open, "KEYB.COM",
                                     "Rename keeps both files: the new one is saved as KEYB~2.COM.", &apply_all );
        if ( r == MZDISK_DLG_DUP_OVERWRITE ) overwrite = true;
    };
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame ( ImGuiKey_None, body );
    TEST_ASSERT_EQ_INT ( r, MZDISK_DLG_DUP_PENDING );
    run_frame ( ImGuiKey_Enter, body );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r, MZDISK_DLG_DUP_CANCEL );
    TEST_ASSERT ( !overwrite, "Enter nesmí zvolit Overwrite" );
    TEST_ASSERT ( !open, "open == false" );
    return 0;
}


/** @brief Zaškrtávátko Apply to all je při každém otevření dotazu vypnuté. */
static int test_dlg_exists_resets_apply_all ( void )
{
    st_TEST_CTX ctx;
    bool open = true;
    bool apply_all = true;
    int r = -1;
    run_frame ( ImGuiKey_None, [&] () {
        r = mzdisk_dlg_file_exists ( "exists2", &open, "KEYB.COM", NULL, &apply_all );
    } );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r, MZDISK_DLG_DUP_PENDING );
    TEST_ASSERT ( !apply_all, "apply_all == false po otevření" );
    return 0;
}


/** @brief Varianta bez Overwrite (cíl Quick Disk): Enter = Cancel, Overwrite nikdy nepřijde. */
static int test_dlg_exists_no_overwrite_enter_cancels ( void )
{
    st_TEST_CTX ctx;
    bool open = true;
    bool apply_all = false;
    int r = -1;
    bool overwrite = false;
    auto body = [&] () {
        r = mzdisk_dlg_file_exists_ex ( "exists_qd", &open, "FILE0", NULL, &apply_all, "Auto rename##qd", NULL, false );
        if ( r == MZDISK_DLG_DUP_OVERWRITE ) overwrite = true;
    };
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame ( ImGuiKey_None, body );
    TEST_ASSERT_EQ_INT ( r, MZDISK_DLG_DUP_PENDING );
    run_frame ( ImGuiKey_Enter, body );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r, MZDISK_DLG_DUP_CANCEL );
    TEST_ASSERT ( !overwrite, "bez Overwrite" );
    TEST_ASSERT ( !open, "open == false" );
    return 0;
}


/** @brief Unsaved Changes (buňka E): Enter = Save, modál zůstane otevřený až do open = false. */
static int test_dlg_unsaved_enter_saves ( void )
{
    st_TEST_CTX ctx;
    bool open = true;
    int r = -1;
    auto body = [&] () {
        r = mzdisk_dlg_unsaved ( "unsaved", &open, "Unsaved Changes", "Disk \"cpmsd.dsk\" has unsaved changes.",
                                 NULL, NULL, 0, "Don't Save##test_ds", "Save##test_save", NULL );
    };
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame ( ImGuiKey_None, body );
    TEST_ASSERT_EQ_INT ( r, MZDISK_DLG_UNSAVED_PENDING );
    run_frame ( ImGuiKey_Enter, body );
    const int r_enter = r;
    const bool open_after_save = open;
    const bool modal_after_save = ImGui::GetTopMostPopupModal () != NULL;
    open = false;
    run_frame ( ImGuiKey_None, body );
    const int r_closed = r;
    const bool modal_after_close = ImGui::GetTopMostPopupModal () != NULL;
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r_enter, MZDISK_DLG_UNSAVED_SAVE );
    TEST_ASSERT ( open_after_save, "Save nechá *open beze změny" );
    TEST_ASSERT ( modal_after_save, "po Save modál zůstává otevřený" );
    TEST_ASSERT_EQ_INT ( r_closed, MZDISK_DLG_UNSAVED_PENDING );
    TEST_ASSERT ( !modal_after_close, "open = false modál zavře" );
    return 0;
}


/**
 * @brief Jeden snímek formulářového modálu s jedním řádkem.
 * @param open       Stav modálu.
 * @param ok_enabled Povolení OK.
 * @param submit     Enter v poli formuláře.
 * @return Výsledek mzdisk_dlg_form_end(), -2 když begin vrátil false.
 */
static int form_frame_body ( bool *open, bool ok_enabled, bool submit )
{
    const char *labels[1] = { "New name" };
    if ( !mzdisk_dlg_form_begin ( "form", open, "Put file as...", labels, 1, ui_px ( 200.0f ) ) ) return -2;
    ui_form_row ( labels[0] );
    ImGui::TextUnformatted ( "KEYB.COM" );
    return mzdisk_dlg_form_end ( NULL, "OK##test_form_ok", ok_enabled, submit );
}


/** @brief Formulář: submit s povoleným OK = 1, se zakázaným OK = -1 (čeká). */
static int test_dlg_form_submit ( void )
{
    st_TEST_CTX ctx;
    bool open = true;
    int r = -1;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = form_frame_body ( &open, true, false ); } );
    }
    TEST_ASSERT_EQ_INT ( r, -1 );
    run_frame ( ImGuiKey_None, [&] () { r = form_frame_body ( &open, false, true ); } );
    const int r_disabled = r;
    const bool open_disabled = open;
    run_frame ( ImGuiKey_None, [&] () { r = form_frame_body ( &open, true, true ); } );
    const int r_enabled = r;
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r_disabled, -1 );
    TEST_ASSERT ( open_disabled, "zakázané OK modál nezavře" );
    TEST_ASSERT_EQ_INT ( r_enabled, 1 );
    TEST_ASSERT ( !open, "open == false po potvrzení" );
    return 0;
}


/** @brief Formulář: Esc bez aktivního prvku = Cancel (0). */
static int test_dlg_form_esc_cancels ( void )
{
    st_TEST_CTX ctx;
    bool open = true;
    int r = -1;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = form_frame_body ( &open, true, false ); } );
    }
    run_frame ( ImGuiKey_Escape, [&] () { r = form_frame_body ( &open, true, false ); } );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r, 0 );
    TEST_ASSERT ( !open, "open == false po Esc" );
    return 0;
}


/**
 * @brief Tělo snímku destruktivního formuláře (vzor Shrink Image): jeden řádek, varování, červené tlačítko.
 * @param open Stav modálu.
 * @return Výsledek mzdisk_dlg_form_end_danger(), -2 když begin vrátil false.
 */
static int danger_form_body ( bool *open )
{
    const char *labels[1] = { "New total tracks" };
    if ( !mzdisk_dlg_form_begin ( "form_danger", open, "Shrink Image", labels, 1, ui_px ( 200.0f ) ) ) return -2;
    ui_form_row ( labels[0] );
    ImGui::TextUnformatted ( "158" );
    return mzdisk_dlg_form_end_danger ( NULL, "WARNING: Data on removed tracks will be permanently lost!",
                                        "Shrink##test_shrink", true );
}


/** @brief Destruktivní formulář: Enter = Cancel (0), nikdy 1, modál se zavře. */
static int test_dlg_form_danger_enter_cancels ( void )
{
    st_TEST_CTX ctx;
    bool open = true;
    int r = -1;
    bool confirmed = false;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = danger_form_body ( &open ); } );
        if ( r == 1 ) confirmed = true;
    }
    TEST_ASSERT_EQ_INT ( r, -1 );
    run_frame ( ImGuiKey_Enter, [&] () { r = danger_form_body ( &open ); } );
    if ( r == 1 ) confirmed = true;
    const int r_enter = r;
    run_frame ( ImGuiKey_None, [&] () { r = danger_form_body ( &open ); } );
    if ( r == 1 ) confirmed = true;
    const bool modal_left = ImGui::GetTopMostPopupModal () != NULL;
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r_enter, 0 );
    TEST_ASSERT ( !confirmed, "Enter nesmí potvrdit destruktivní formulář" );
    TEST_ASSERT ( !open, "open == false po Cancel" );
    TEST_ASSERT ( !modal_left, "modál zavřený" );
    return 0;
}


/** @brief Destruktivní formulář: Esc = Cancel (0). */
static int test_dlg_form_danger_esc_cancels ( void )
{
    st_TEST_CTX ctx;
    bool open = true;
    int r = -1;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = danger_form_body ( &open ); } );
    }
    run_frame ( ImGuiKey_Escape, [&] () { r = danger_form_body ( &open ); } );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r, 0 );
    TEST_ASSERT ( !open, "open == false po Esc" );
    return 0;
}


/**
 * @brief Tělo snímku formuláře s rozbalovacím popupem nad sebou (jako combo User v Put file as...).
 * @param open       Stav modálu.
 * @param open_popup true = v tomto snímku otevřít popup "##test_popup" nad formulářem.
 * @return Výsledek mzdisk_dlg_form_end(), -2 když begin vrátil false.
 */
static int form_popup_frame_body ( bool *open, bool open_popup )
{
    const char *labels[1] = { "User" };
    if ( !mzdisk_dlg_form_begin ( "form_popup", open, "Put file as...", labels, 1, ui_px ( 200.0f ) ) ) return -2;
    ui_form_row ( labels[0] );
    if ( open_popup ) ImGui::OpenPopup ( "##test_popup" );
    if ( ImGui::BeginPopup ( "##test_popup" ) ) {
        ImGui::TextUnformatted ( "15" );
        ImGui::EndPopup ();
    }
    return mzdisk_dlg_form_end ( NULL, "OK##test_form_ok", true, false );
}


/**
 * @brief Formulář s otevřeným popupem (combo): první Esc zavře jen popup, formulář zůstane; druhý Esc ho zruší.
 *
 * Navigace ImGui zavře Esc-em popup nad modálem (NavUpdateCancelRequest)
 * a klávesu si nepřivlastní, takže by ji formulář v témže snímku vzal
 * jako Cancel.
 */
static int test_dlg_form_esc_closes_popup_first ( void )
{
    st_TEST_CTX ctx;
    bool open = true;
    int r = -1;
    const ImGuiPopupFlags any = ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = form_popup_frame_body ( &open, false ); } );
    }
    const int depth_form = GImGui->OpenPopupStack.Size;
    run_frame ( ImGuiKey_None, [&] () { r = form_popup_frame_body ( &open, true ); } );
    run_frame ( ImGuiKey_None, [&] () { r = form_popup_frame_body ( &open, false ); } );
    const int depth_popup = GImGui->OpenPopupStack.Size;
    run_frame ( ImGuiKey_Escape, [&] () { r = form_popup_frame_body ( &open, false ); } );
    const int r_first = r;
    const bool open_first = open;
    const int depth_after = GImGui->OpenPopupStack.Size;
    ImGuiWindow *top = ImGui::GetTopMostPopupModal ();
    const bool form_on_top = top && strcmp ( top->Name, "Put file as...###form_popup" ) == 0;
    run_frame ( ImGuiKey_None, [&] () { r = form_popup_frame_body ( &open, false ); } );
    run_frame ( ImGuiKey_Escape, [&] () { r = form_popup_frame_body ( &open, false ); } );
    const int r_second = r;
    const bool any_open = ImGui::IsPopupOpen ( (ImGuiID) 0, any );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( depth_form, 1 );
    TEST_ASSERT_EQ_INT ( depth_popup, 2 );
    TEST_ASSERT_EQ_INT ( r_first, -1 );
    TEST_ASSERT ( open_first, "první Esc formulář nezavře" );
    TEST_ASSERT_EQ_INT ( depth_after, 1 );
    TEST_ASSERT ( form_on_top, "formulář zůstal na zásobníku modálů" );
    TEST_ASSERT_EQ_INT ( r_second, 0 );
    TEST_ASSERT ( !open, "druhý Esc formulář zrušil" );
    TEST_ASSERT ( !any_open, "po zrušení není otevřený žádný popup" );
    return 0;
}


/**
 * @brief Zpráva (MM) čeká, dokud je otevřený jiný modál, a ten nezavře; po jeho zavření se otevře.
 */
static int test_dlg_message_waits ( void )
{
    st_TEST_CTX ctx;
    st_MZDISK_DLG_CONFIRM ca = confirm_spec ( false );
    ca.title = "First";
    bool open_a = true, open_m = false;
    int ra = -1, rm = -1;
    auto body = [&] () {
        ImGui::SetNextWindowPos ( ImVec2 ( 50.0f, 50.0f ) );
        ImGui::SetNextWindowSize ( ImVec2 ( 400.0f, 300.0f ) );
        ImGui::Begin ( "A", NULL, ImGuiWindowFlags_NoSavedSettings );
        ra = mzdisk_dlg_confirm ( "a", &open_a, &ca );
        ImGui::End ();
        ImGui::SetNextWindowPos ( ImVec2 ( 700.0f, 50.0f ) );
        ImGui::SetNextWindowSize ( ImVec2 ( 400.0f, 300.0f ) );
        ImGui::Begin ( "B", NULL, ImGuiWindowFlags_NoSavedSettings );
        rm = mzdisk_dlg_message ( "msg", &open_m, "Error", "Disk full" );
        ImGui::End ();
    };
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
    /* zpráva vznikne až při otevřeném prvním modálu */
    open_m = true;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
    ImGuiWindow *top1 = ImGui::GetTopMostPopupModal ();
    const bool a_on_top = top1 && strcmp ( top1->Name, "First###a" ) == 0;
    const int rm1 = rm;
    const bool oa1 = open_a, om1 = open_m;
    run_frame_raw ( ImGuiKey_Escape, body );
    const int ra2 = ra;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
    ImGuiWindow *top2 = ImGui::GetTopMostPopupModal ();
    const bool m_on_top = top2 && strcmp ( top2->Name, "Error###msg" ) == 0;
    const bool om2 = open_m;
    run_frame_raw ( ImGuiKey_Enter, body );
    const int rm3 = rm;
    const bool om3 = open_m;
    ctx.destroy ();
    TEST_ASSERT ( a_on_top, "první modál zůstává nahoře" );
    TEST_ASSERT ( oa1, "první modál zůstal otevřený" );
    TEST_ASSERT_EQ_INT ( rm1, -1 );
    TEST_ASSERT ( om1, "zpráva čeká" );
    TEST_ASSERT_EQ_INT ( ra2, 0 );
    TEST_ASSERT ( m_on_top, "po zavření prvního je otevřená zpráva" );
    TEST_ASSERT ( om2, "zpráva čeká na OK" );
    TEST_ASSERT_EQ_INT ( rm3, 1 );
    TEST_ASSERT ( !om3, "Enter zprávu zavřel" );
    return 0;
}


/** @brief Chybový modál (buňka C): Enter zavře (1) a vynuluje stav. */
static int test_dlg_error_enter_closes ( void )
{
    st_TEST_CTX ctx;
    st_MZDISK_ERROR_DIALOG e;
    memset ( &e, 0, sizeof ( e ) );
    mzdisk_dlg_error_set_text ( &e, "Save failed", "C:/mz800/disks/cpmsd.dsk", "Write protected",
                               "The disk stays open with unsaved changes." );
    int r = -1;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_error ( "err", &e ); } );
    }
    TEST_ASSERT_EQ_INT ( r, -1 );
    TEST_ASSERT ( e.open, "chyba čeká" );
    run_frame ( ImGuiKey_Enter, [&] () { r = mzdisk_dlg_error ( "err", &e ); } );
    ctx.destroy ();
    TEST_ASSERT_EQ_INT ( r, 1 );
    TEST_ASSERT ( !e.open, "e.open == false po Enter" );
    return 0;
}


/** @brief Modál stojí uprostřed okna, ze kterého se volá (800, 350), ne uprostřed obrazovky. */
static int test_dlg_centered_over_caller ( void )
{
    st_TEST_CTX ctx;
    const st_MZDISK_DLG_CONFIRM c = confirm_spec ( true );
    bool open = true;
    for ( int i = 0; i < 4; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { (void) mzdisk_dlg_confirm ( "center", &open, &c ); } );
    }
    ImGuiWindow *w = ImGui::FindWindowByName ( "Format File Area###center" );
    float cx = -1.0f, cy = -1.0f;
    if ( w ) {
        cx = w->Pos.x + w->Size.x * 0.5f;
        cy = w->Pos.y + w->Size.y * 0.5f;
    }
    ctx.destroy ();
    TEST_ASSERT_NOT_NULL ( w );
    TEST_ASSERT ( fabsf ( cx - 800.0f ) <= 1.0f, "střed x do 1 px od 800" );
    TEST_ASSERT ( fabsf ( cy - 350.0f ) <= 1.0f, "střed y do 1 px od 350" );
    return 0;
}


/** @brief Druhý modál čeká, dokud je otevřený první, a první nezavře; po zavření prvního se otevře. */
static int test_dlg_second_modal_waits ( void )
{
    st_TEST_CTX ctx;
    st_MZDISK_DLG_CONFIRM ca = confirm_spec ( false );
    st_MZDISK_DLG_CONFIRM cb = confirm_spec ( false );
    ca.title = "First";
    cb.title = "Second";
    bool open_a = true, open_b = true;
    int ra = -1, rb = -1;
    auto body = [&] () {
        ImGui::SetNextWindowPos ( ImVec2 ( 50.0f, 50.0f ) );
        ImGui::SetNextWindowSize ( ImVec2 ( 400.0f, 300.0f ) );
        ImGui::Begin ( "A", NULL, ImGuiWindowFlags_NoSavedSettings );
        ra = mzdisk_dlg_confirm ( "a", &open_a, &ca );
        ImGui::End ();
        ImGui::SetNextWindowPos ( ImVec2 ( 700.0f, 50.0f ) );
        ImGui::SetNextWindowSize ( ImVec2 ( 400.0f, 300.0f ) );
        ImGui::Begin ( "B", NULL, ImGuiWindowFlags_NoSavedSettings );
        rb = mzdisk_dlg_confirm ( "b", &open_b, &cb );
        ImGui::End ();
    };
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
    ImGuiWindow *top1 = ImGui::GetTopMostPopupModal ();
    const bool a_on_top = top1 && strcmp ( top1->Name, "First###a" ) == 0;
    const int ra1 = ra, rb1 = rb;
    const bool oa1 = open_a, ob1 = open_b;
    /* první modál zavřít (Esc = Cancel), druhý se pak otevře */
    run_frame_raw ( ImGuiKey_Escape, body );
    const int ra2 = ra;
    run_frame_raw ( ImGuiKey_None, body );
    ImGuiWindow *top2 = ImGui::GetTopMostPopupModal ();
    const bool b_on_top = top2 && strcmp ( top2->Name, "Second###b" ) == 0;
    const int rb2 = rb;
    const bool ob2 = open_b;
    ctx.destroy ();
    TEST_ASSERT ( a_on_top, "první modál je otevřený" );
    TEST_ASSERT_EQ_INT ( ra1, -1 );
    TEST_ASSERT_EQ_INT ( rb1, -1 );
    TEST_ASSERT ( oa1 && ob1, "oba čekají" );
    TEST_ASSERT_EQ_INT ( ra2, 0 );
    TEST_ASSERT ( b_on_top, "po zavření prvního je otevřený druhý" );
    TEST_ASSERT_EQ_INT ( rb2, -1 );
    TEST_ASSERT ( ob2, "druhý čeká na volbu" );
    return 0;
}


/**
 * @brief Modál otevřený v okně bez fokusu vrátí po zavření fokus tomuto oknu, ne oknu, kde byl uživatel předtím.
 *
 * Drag and drop: uživatel táhne z okna A, dotaz se otevře v cílovém okně B. Dřív se po odpovědi vrátil fokus
 * oknu A a globální zkratky (Ctrl+S) mířily na ně. Platí pro modál vrstvy i pro
 * mzdisk_dlg_message(). Modál v okně s fokusem chování nemění.
 */
static int test_dlg_focus_returns_to_host ( void )
{
    for ( int message = 0; message < 2; message++ ) {
        for ( int host = 0; host < 2; host++ ) {
            st_TEST_CTX ctx;
            const st_MZDISK_DLG_CONFIRM c = confirm_spec ( false );
            bool open = false;
            int r = -1;
            auto body = [&] () {
                for ( int w = 0; w < 2; w++ ) {
                    ImGui::SetNextWindowPos ( ImVec2 ( w ? 700.0f : 50.0f, 50.0f ) );
                    ImGui::SetNextWindowSize ( ImVec2 ( 400.0f, 300.0f ) );
                    ImGui::Begin ( w ? "B" : "A", NULL, ImGuiWindowFlags_NoSavedSettings );
                    if ( w == host ) {
                        r = message ? mzdisk_dlg_message ( "msg", &open, "Message", "Text" )
                                    : mzdisk_dlg_confirm ( "ask", &open, &c );
                    }
                    ImGui::End ();
                }
            };
            for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
            ImGui::FocusWindow ( ImGui::FindWindowByName ( "A" ) );
            run_frame_raw ( ImGuiKey_None, body );
            open = true;
            for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
            const bool shown = ImGui::GetTopMostPopupModal () != NULL;
            run_frame_raw ( ImGuiKey_Escape, body );
            const int answer = r;
            for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
            const ImGuiWindow *nav = GImGui->NavWindow;
            const bool on_host = nav && strcmp ( nav->RootWindow->Name, host ? "B" : "A" ) == 0;
            ctx.destroy ();
            TEST_ASSERT ( shown, "modál se otevřel" );
            TEST_ASSERT ( answer != -1, "Esc modál zavřel" );
            TEST_ASSERT ( on_host, "fokus má okno, ve kterém se modál ptal" );
        }
    }
    return 0;
}


/** @brief Falešná platforma testu viewportů: aktivní okno systému a počet aktivací z aplikace. */
struct st_FAKE_PLATFORM {
    ImGuiID focused;    /**< ID viewportu s aktivním oknem systému; 0 = aktivní je jiná aplikace. */
    int set_focus;      /**< Kolikrát aplikace volala Platform_SetWindowFocus. */
    bool async_focus;   /**< true = aktivace z aplikace se projeví až později (X11), test ji provede sám. */
};

/** @brief Stav falešné platformy (fake_platform_install() ho vynuluje). */
static st_FAKE_PLATFORM s_fake;


/**
 * @brief Zapne viewporty v aktuálním kontextu nad falešnou platformou bez skutečných oken.
 * @pre Před prvním snímkem kontextu. Každý snímek musí skončit ImGui::UpdatePlatformWindows().
 * @post Aktivní je hlavní okno; polohu a velikost oken drží viewport, uživatel je nemění.
 */
static void fake_platform_install ( void )
{
    ImGuiIO &io = ImGui::GetIO ();
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    io.BackendFlags |= ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports;
    ImGuiViewport *main_vp = ImGui::GetMainViewport ();
    main_vp->PlatformHandle = &s_fake;
    s_fake.focused = main_vp->ID;
    s_fake.set_focus = 0;
    s_fake.async_focus = false;

    ImGuiPlatformIO &pio = ImGui::GetPlatformIO ();
    pio.Platform_CreateWindow = [] ( ImGuiViewport *vp ) { vp->PlatformHandle = &s_fake; };
    pio.Platform_DestroyWindow = [] ( ImGuiViewport *vp ) { vp->PlatformHandle = NULL; };
    pio.Platform_ShowWindow = [] ( ImGuiViewport * ) {};
    pio.Platform_SetWindowPos = [] ( ImGuiViewport *, ImVec2 ) {};
    pio.Platform_GetWindowPos = [] ( ImGuiViewport *vp ) { return vp->Pos; };
    pio.Platform_SetWindowSize = [] ( ImGuiViewport *, ImVec2 ) {};
    pio.Platform_GetWindowSize = [] ( ImGuiViewport *vp ) { return vp->Size; };
    pio.Platform_SetWindowTitle = [] ( ImGuiViewport *, const char * ) {};
    pio.Platform_GetWindowMinimized = [] ( ImGuiViewport * ) { return false; };
    pio.Platform_GetWindowFocus = [] ( ImGuiViewport *vp ) { return vp->ID == s_fake.focused; };
    pio.Platform_SetWindowFocus = [] ( ImGuiViewport *vp ) {
        if ( !s_fake.async_focus ) s_fake.focused = vp->ID;
        s_fake.set_focus++;
    };
    ImGuiPlatformMonitor mon;
    mon.MainSize = mon.WorkSize = ImVec2 ( 4000.0f, 2000.0f );
    pio.Monitors.push_back ( mon );
}


/**
 * @brief Modál v jiném okně systému toto okno aktivuje, i když fokus ImGui už má; jiné aplikaci popředí nebere.
 *
 * Případy: 0 = fokus i aktivní okno má A (drag and drop), 1 = fokus ImGui má B, aktivní je hlavní okno
 * (po souborovém dialogu nad hlavním oknem), 2 = aktivní je jiná aplikace.
 */
static int test_dlg_focus_activates_os_window ( void )
{
    for ( int variant = 0; variant < 3; variant++ ) {
        st_TEST_CTX ctx;
        fake_platform_install ();
        const st_MZDISK_DLG_CONFIRM c = confirm_spec ( false );
        bool open = false;
        auto frame = [&] ( ImGuiKey key ) {
            run_frame_raw ( key, [&] () {
                ImGui::SetNextWindowPos ( ImVec2 ( 50.0f, 50.0f ) );
                ImGui::SetNextWindowSize ( ImVec2 ( 400.0f, 300.0f ) );
                ImGui::Begin ( "A", NULL, ImGuiWindowFlags_NoSavedSettings );
                ImGui::End ();
                ImGui::SetNextWindowPos ( ImVec2 ( 2000.0f, 50.0f ) );
                ImGui::SetNextWindowSize ( ImVec2 ( 900.0f, 700.0f ) );
                ImGui::Begin ( "B", NULL, ImGuiWindowFlags_NoSavedSettings );
                (void) mzdisk_dlg_confirm ( "ask", &open, &c );
                ImGui::End ();
            } );
            ImGui::UpdatePlatformWindows ();
        };
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ( ImGuiKey_None );
        ImGuiWindow *b = ImGui::FindWindowByName ( "B" );
        const ImGuiID vp_a = ImGui::GetMainViewport ()->ID, vp_b = b->Viewport->ID;
        s_fake.focused = vp_a;
        frame ( ImGuiKey_None );
        ImGui::FocusWindow ( variant == 1 ? b : ImGui::FindWindowByName ( "A" ) );
        s_fake.focused = variant == 2 ? 0 : vp_a;
        frame ( ImGuiKey_None );
        s_fake.set_focus = 0;
        const char *nav_before = GImGui->NavWindow ? GImGui->NavWindow->RootWindow->Name : "";
        const bool prepared = vp_a != vp_b && strcmp ( nav_before, variant == 1 ? "B" : "A" ) == 0;
        open = true;
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ( ImGuiKey_None );
        const ImGuiID focused = s_fake.focused;
        const int calls = s_fake.set_focus;
        frame ( ImGuiKey_Escape );
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ( ImGuiKey_None );
        const bool nav_b = GImGui->NavWindow && GImGui->NavWindow->RootWindow == b;
        const bool closed = !open;
        ImGui::DestroyPlatformWindows ();
        ImGui::GetMainViewport ()->PlatformHandle = NULL;
        ctx.destroy ();
        TEST_ASSERT ( prepared, "okna leží ve dvou oknech systému a fokus je připravený" );
        TEST_ASSERT_EQ_INT ( calls, variant == 2 ? 0 : 1 );
        TEST_ASSERT ( focused == ( variant == 2 ? 0 : vp_b ), "aktivní okno systému" );
        TEST_ASSERT ( closed && nav_b, "po odpovědi má fokus okno, které se ptalo" );
    }
    return 0;
}


/**
 * @brief Hlavní okno aktivované titulkem nebo Alt+Tab dostane fokus ImGui.
 *
 * Případy: 0 = aktivuje se hlavní okno, které při předchozí aktivaci fokus ImGui nemělo (nově odpojené okno),
 * 1 = fokus nemá žádné okno, ale aktivní je jiná aplikace: nic se nemění, 2 = fokus má odpojené okno: nic se nemění.
 */
static int test_dlg_main_window_regains_focus ( void )
{
    for ( int variant = 0; variant < 3; variant++ ) {
        st_TEST_CTX ctx;
        fake_platform_install ();
        ImGui::GetIO ().ConfigViewportsPlatformFocusSetsImGuiFocus = true;
        auto frame = [&] () {
            run_frame_raw ( ImGuiKey_None, [&] () {
                mzdisk_dlg_main_focus_new_frame ( "##MainWindow" );
                ImGui::SetNextWindowPos ( ImVec2 ( 0.0f, 0.0f ) );
                ImGui::SetNextWindowSize ( ImGui::GetIO ().DisplaySize );
                ImGui::Begin ( "##MainWindow", NULL, ImGuiWindowFlags_NoSavedSettings
                                                     | ImGuiWindowFlags_NoBringToFrontOnFocus );
                ImGui::BeginChild ( "panel", ImVec2 ( 100.0f, 100.0f ) );
                ImGui::EndChild ();
                ImGui::End ();
                ImGui::SetNextWindowPos ( ImVec2 ( 2000.0f, 50.0f ) );
                ImGui::SetNextWindowSize ( ImVec2 ( 900.0f, 700.0f ) );
                ImGui::Begin ( "B", NULL, ImGuiWindowFlags_NoSavedSettings );
                ImGui::End ();
            } );
            ImGui::UpdatePlatformWindows ();
        };
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ();
        ImGuiWindow *b = ImGui::FindWindowByName ( "B" );
        ImGuiWindow *main_win = ImGui::FindWindowByName ( "##MainWindow" );
        ImGuiWindow *child = main_win->DC.ChildWindows.Size > 0 ? main_win->DC.ChildWindows[0] : NULL;
        const ImGuiID vp_main = ImGui::GetMainViewport ()->ID, vp_b = b->Viewport->ID;
        /* panel hlavního okna měl fokus, pak ho dostalo odpojené okno, jehož okno systému ještě aktivní není */
        s_fake.focused = vp_main;
        if ( child ) ImGui::FocusWindow ( child );
        frame ();
        ImGui::FocusWindow ( b );
        frame ();
        s_fake.focused = vp_b;
        frame ();
        const bool prepared = vp_main != vp_b && child && GImGui->NavWindow == b;
        s_fake.set_focus = 0;
        if ( variant == 0 ) s_fake.focused = vp_main;
        if ( variant == 1 ) {
            s_fake.focused = 0;
            ImGui::FocusWindow ( NULL );
        }
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ();
        const ImGuiWindow *nav = GImGui->NavWindow;
        const int calls = s_fake.set_focus;
        ImGui::DestroyPlatformWindows ();
        ImGui::GetMainViewport ()->PlatformHandle = NULL;
        ctx.destroy ();
        TEST_ASSERT ( prepared, "dvě okna systému a fokus v odpojeném" );
        TEST_ASSERT ( nav == ( variant == 0 ? child : variant == 1 ? NULL : b ), "okno s fokusem ImGui" );
        TEST_ASSERT_EQ_INT ( calls, 0 );
    }
    return 0;
}


/**
 * @brief Modál odpojeného okna, které se překrývá s hlavním, se nevloží do hlavního okna.
 *
 * Případy: odpojené okno leží pod hlavním nebo je aktivní nad ním; modál se do něj vejde nebo ho přesahuje.
 * Aktivace okna systému se pod X11 projeví až po několika snímcích. Modál, který by ImGui mezitím vložil do
 * hlavního okna, by odpojené okno po zvednutí zakrylo.
 */
static int test_dlg_hidden_window_keeps_modal ( void )
{
    for ( int variant = 0; variant < 4; variant++ ) {
        const bool fits = ( variant & 1 ) == 0;
        const bool hidden = variant < 2;
        st_TEST_CTX ctx;
        fake_platform_install ();
        const st_MZDISK_DLG_CONFIRM c = confirm_spec ( false );
        bool open = false;
        const float right = ImGui::GetIO ().DisplaySize.x;
        const float w = fits ? 900.0f : 250.0f;
        auto frame = [&] ( ImGuiKey key ) {
            run_frame_raw ( key, [&] () {
                ImGui::SetNextWindowPos ( ImVec2 ( fits ? right - w + 60.0f : right - w - 400.0f, 100.0f ) );
                ImGui::SetNextWindowSize ( ImVec2 ( w, fits ? 500.0f : 60.0f ) );
                ImGuiWindowClass own;
                own.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;  /* okno zůstane odpojené */
                ImGui::SetNextWindowClass ( &own );
                ImGui::Begin ( "B", NULL, ImGuiWindowFlags_NoSavedSettings );
                (void) mzdisk_dlg_confirm ( "ask", &open, &c );
                ImGui::End ();
            } );
            ImGui::UpdatePlatformWindows ();
        };
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ( ImGuiKey_None );
        const ImGuiID vp_main = ImGui::GetMainViewport ()->ID;
        const ImGuiID vp_b = ImGui::FindWindowByName ( "B" )->Viewport->ID;
        /* uživatel aktivoval odpojené okno a pak hlavní, které ho zakrylo */
        s_fake.focused = vp_b;
        frame ( ImGuiKey_None );
        if ( hidden ) s_fake.focused = vp_main;
        frame ( ImGuiKey_None );
        s_fake.set_focus = 0;
        s_fake.async_focus = true;
        open = true;
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ( ImGuiKey_None );
        s_fake.focused = vp_b;
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ( ImGuiKey_None );
        const ImGuiWindow *modal = ImGui::GetTopMostPopupModal ();
        const ImGuiID vp_modal = modal ? modal->Viewport->ID : vp_main;
        const int calls = s_fake.set_focus;
        /* uživatel klikne do hlavního okna (to je potom nad odpojeným) a zpět */
        s_fake.focused = vp_main;
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ( ImGuiKey_None );
        s_fake.focused = vp_b;
        for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) frame ( ImGuiKey_None );
        modal = ImGui::GetTopMostPopupModal ();
        const ImGuiID vp_back = modal ? modal->Viewport->ID : vp_main;
        ImGui::DestroyPlatformWindows ();
        ImGui::GetMainViewport ()->PlatformHandle = NULL;
        ctx.destroy ();
        TEST_ASSERT ( vp_b != vp_main, "okno je odpojené" );
        TEST_ASSERT ( ( calls > 0 ) == hidden, "aktivuje se jen zakryté okno" );
        TEST_ASSERT ( vp_modal != vp_main, "modál neleží v zakrytém hlavním okně" );
        TEST_ASSERT ( vp_back != vp_main, "modál zůstane ve vlastním okně i po kliknutí do hlavního okna a zpět" );
    }
    return 0;
}


/**
 * @brief Nemodální okno začaté uvnitř hostitele (Raw I/O, New Disk) s fokusem zůstane po modálu hostitele nad ním.
 */
static int test_dlg_focus_keeps_tool_window ( void )
{
    st_TEST_CTX ctx;
    const st_MZDISK_DLG_CONFIRM c = confirm_spec ( false );
    bool open = false;
    auto body = [&] () {
        ImGui::SetNextWindowPos ( ImVec2 ( 50.0f, 50.0f ), ImGuiCond_Appearing );
        ImGui::SetNextWindowSize ( ImVec2 ( 900.0f, 600.0f ), ImGuiCond_Appearing );
        ImGui::Begin ( "host", NULL, ImGuiWindowFlags_NoSavedSettings );
        ImGui::SetNextWindowPos ( ImVec2 ( 100.0f, 100.0f ), ImGuiCond_Appearing );
        ImGui::SetNextWindowSize ( ImVec2 ( 300.0f, 200.0f ), ImGuiCond_Appearing );
        ImGui::Begin ( "tool", NULL, ImGuiWindowFlags_NoSavedSettings );
        ImGui::End ();
        (void) mzdisk_dlg_confirm ( "ask", &open, &c );
        ImGui::End ();
    };
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
    ImGuiWindow *host = ImGui::FindWindowByName ( "host" );
    ImGuiWindow *tool = ImGui::FindWindowByName ( "tool" );
    ImGui::FocusWindow ( tool );
    run_frame_raw ( ImGuiKey_None, body );
    open = true;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
    const bool shown = ImGui::GetTopMostPopupModal () != NULL;
    run_frame_raw ( ImGuiKey_Escape, body );
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame_raw ( ImGuiKey_None, body );
    const bool nav_tool = GImGui->NavWindow && GImGui->NavWindow->RootWindow == tool;
    const bool above = ImGui::IsWindowAbove ( tool, host );
    ctx.destroy ();
    TEST_ASSERT ( shown, "modál se otevřel" );
    TEST_ASSERT ( nav_tool, "fokus se vrátil nemodálnímu oknu" );
    TEST_ASSERT ( above, "nemodální okno zůstalo nad hostitelem" );
    return 0;
}


/**
 * @brief ID tlačítka patičky modálu vrstvy (ui_dialog_footer_* uvnitř popupu).
 *
 * Patička skládá ID jako PushID("##ui_dialog_footer") v okně popupu
 * a pak popisek tlačítka (ui_form.cpp, ui_form_footer_begin()).
 *
 * @param popup Okno modálu; NULL = 0.
 * @param label Popisek tlačítka ve tvaru, jaký dostala patička (např. z _L()).
 * @return ID tlačítka.
 */
static ImGuiID footer_button_id ( const ImGuiWindow *popup, const char *label )
{
    if ( !popup ) return 0;
    const ImGuiID footer = ImHashStr ( "##ui_dialog_footer", 0, popup->ID );
    return ImHashStr ( label, 0, footer );
}


/**
 * @brief Jeden destruktivní modál pro test_dlg_enter_on_hidden_danger_focus().
 *
 * @param popup_name Jméno okna modálu ("<titulek>###<id>").
 * @param arrows     Počet stisků šipky vpravo z Cancel na destruktivní tlačítko.
 * @param body       Volání modálu; vrací true, když modál v tomto snímku potvrdil destruktivní akci.
 * @param focus_on_cancel Výstup: fokus po otevření stál na Cancel.
 * @param left_cancel     Výstup: šipky fokus z Cancel přesunuly.
 * @return true = destruktivní akce byla v některém snímku potvrzena.
 */
template <typename F> static bool hidden_danger_case ( const char *popup_name, int arrows, F body,
                                                         bool *focus_on_cancel, bool *left_cancel )
{
    bool confirmed = false;
    auto frame = [&] ( ImGuiKey key ) { run_frame ( key, [&] () { if ( body () ) confirmed = true; } ); };
    for ( int i = 0; i < TEST_GUARD_FRAMES; i++ ) frame ( ImGuiKey_None );
    const ImGuiID cancel_id = footer_button_id ( ImGui::FindWindowByName ( popup_name ), _L ( "Cancel" ) );
    *focus_on_cancel = cancel_id != 0 && GImGui->NavId == cancel_id;
    for ( int i = 0; i < arrows; i++ ) {
        frame ( ImGuiKey_RightArrow );
        frame ( ImGuiKey_None );
    }
    *left_cancel = GImGui->NavId != 0 && GImGui->NavId != cancel_id;
    /* fokus zůstává na destruktivním tlačítku, ale kurzor navigace není vidět (např. po pohybu myši) */
    GImGui->NavCursorVisible = false;
    frame ( ImGuiKey_Enter );
    frame ( ImGuiKey_None );
    return confirmed;
}


/**
 * @brief Enter při fokusu na destruktivním tlačítku se skrytým kurzorem navigace nikdy nepotvrdí (A, F, B, dotaz ztráty).
 *
 * Po otevření má fokus Cancel; šipky vpravo ho přesunou na destruktivní
 * tlačítko a kurzor navigace se před snímkem s Enterem skryje. Navigace
 * ImGui pak Enter nevykoná (NavActivateId == 0), takže by ho vzalo jen
 * tlačítko s takes_enter == true: test hlídá, že destruktivní tlačítko
 * Enter nebere.
 */
static int test_dlg_enter_on_hidden_danger_focus ( void )
{
    bool focus_a = false, left_a = false, focus_f = false, left_f = false, focus_b = false, left_b = false;
    bool conf_a = false, conf_f = false, conf_b = false;
    {
        st_TEST_CTX ctx;
        const st_MZDISK_DLG_CONFIRM c = confirm_spec ( true );
        bool open = true;
        conf_a = hidden_danger_case ( "Format File Area###hd_a", 1,
                                      [&] () { return mzdisk_dlg_confirm ( "hd_a", &open, &c ) == 1; }, &focus_a, &left_a );
        ctx.destroy ();
    }
    {
        st_TEST_CTX ctx;
        const char *items[3] = { "CMT.COM (user 0)", "KEYB.COM (user 0)", "TIME.COM (user 0)" };
        bool open = true;
        conf_f = hidden_danger_case ( "Delete 3 files?###hd_f", 1,
                                      [&] () {
                                          return mzdisk_dlg_confirm_list ( "hd_f", &open, "Delete 3 files?", items, 3,
                                                                           "Delete##test_del" ) == 1;
                                      },
                                      &focus_f, &left_f );
        ctx.destroy ();
    }
    {
        st_TEST_CTX ctx;
        bool open = true;
        bool apply_all = false;
        conf_b = hidden_danger_case ( "File already exists###hd_b", 3,
                                      [&] () {
                                          return mzdisk_dlg_file_exists ( "hd_b", &open, "KEYB.COM", NULL, &apply_all )
                                                 == MZDISK_DLG_DUP_OVERWRITE;
                                      },
                                      &focus_b, &left_b );
        ctx.destroy ();
    }
    bool focus_l = false, left_l = false, conf_l = false;
    {
        st_TEST_CTX ctx;
        const char *items[1] = { "LOADER" };
        const char *details[1] = { "comment" };
        bool open = true;
        conf_l = hidden_danger_case ( "Move files###hd_l", 2,
                                      [&] () {
                                          return mzdisk_dlg_move_loss ( "hd_l", &open, "Text", items, details, 1, NULL, true )
                                                 == MZDISK_DLG_LOSS_MOVE;
                                      },
                                      &focus_l, &left_l );
        ctx.destroy ();
    }
    bool focus_c = false, left_c = false, conf_c = false;
    {
        st_TEST_CTX ctx;
        bool open = true;
        conf_c = hidden_danger_case ( "File changed on disk###hd_c", 2,
                                      [&] () {
                                          return mzdisk_dlg_file_changed ( "hd_c", &open, "cpmsd.dsk", true )
                                                 == MZDISK_DLG_CHANGED_OVERWRITE;
                                      },
                                      &focus_c, &left_c );
        ctx.destroy ();
    }
    TEST_ASSERT ( focus_c, "změněný soubor: po otevření má fokus Cancel" );
    TEST_ASSERT ( left_c, "změněný soubor: šipky přesunuly fokus z Cancel" );
    TEST_ASSERT ( !conf_c, "změněný soubor: Enter se skrytým kurzorem nesmí zvolit Overwrite" );
    TEST_ASSERT ( focus_l, "ztráta: po otevření má fokus Cancel" );
    TEST_ASSERT ( left_l, "ztráta: šipky přesunuly fokus z Cancel" );
    TEST_ASSERT ( !conf_l, "ztráta: Enter se skrytým kurzorem nesmí zvolit Move anyway" );
    TEST_ASSERT ( focus_a, "A: po otevření má fokus Cancel" );
    TEST_ASSERT ( focus_f, "F: po otevření má fokus Cancel" );
    TEST_ASSERT ( focus_b, "B: po otevření má fokus Cancel" );
    TEST_ASSERT ( left_a && left_f && left_b, "šipky přesunuly fokus z Cancel" );
    TEST_ASSERT ( !conf_a, "A: Enter se skrytým kurzorem nesmí potvrdit Format" );
    TEST_ASSERT ( !conf_f, "F: Enter se skrytým kurzorem nesmí potvrdit Delete" );
    TEST_ASSERT ( !conf_b, "B: Enter se skrytým kurzorem nesmí zvolit Overwrite" );
    return 0;
}


/**
 * @brief Chybový modál, jehož BeginPopupModal() vrátí false (okno skryté), chybu nezahodí: -1 a zůstane otevřený.
 *
 * Simuluje se okno modálu skryté na snímek (průhlednost stylu 0: ImGui
 * okno skryje a Begin() vrátí false, podobně jako u úplně oříznutého okna
 * nebo okna v minimalizovaném viewportu). Popup přitom zůstává otevřený
 * (BeginPopupModal() ho při skrytém okně nezavírá); vrstva dřív chybu
 * vynulovala a příští snímek popup zavřela.
 */
static int test_dlg_error_lost_keeps_error ( void )
{
    st_TEST_CTX ctx;
    st_MZDISK_ERROR_DIALOG e;
    memset ( &e, 0, sizeof ( e ) );
    mzdisk_dlg_error_set_text ( &e, "Save failed", "C:/mz800/disks/cpmsd.dsk", "Write protected", NULL );
    int r = -1;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_error ( "lost", &e ); } );
    }
    ImGuiWindow *w = ImGui::FindWindowByName ( "Save failed###lost" );
    const float alpha = ImGui::GetStyle ().Alpha;
    ImGui::GetStyle ().Alpha = 0.0f;
    run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_error ( "lost", &e ); } );
    ImGui::GetStyle ().Alpha = alpha;
    const int r_lost = r;
    const bool open_lost = e.open;
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) {
        run_frame ( ImGuiKey_None, [&] () { r = mzdisk_dlg_error ( "lost", &e ); } );
    }
    ImGuiWindow *top = ImGui::GetTopMostPopupModal ();
    const bool reopened = top && strcmp ( top->Name, "Save failed###lost" ) == 0;
    const bool open_again = e.open;
    ctx.destroy ();
    TEST_ASSERT_NOT_NULL ( w );
    TEST_ASSERT_EQ_INT ( r_lost, -1 );
    TEST_ASSERT ( open_lost, "chyba zůstává otevřená (e.open)" );
    TEST_ASSERT ( reopened, "chybový modál zůstává na zásobníku popupů" );
    TEST_ASSERT ( open_again, "e.open po dalších snímcích" );
    return 0;
}


/**
 * @brief Změří seznam disků modálu Unsaved Changes s jednou chybou pod položkou.
 *
 * Vytvoří vlastní headless kontext, nechá modál ustálit (TEST_SETTLE_FRAMES
 * snímků) a najde vnořené okno seznamu (`##dlg_unsaved_list`).
 *
 * @param err       Text chyby pod položkou (smí obsahovat '\n').
 * @param size_y    Výstup: výška vnořeného okna seznamu v px (-1 = nenalezeno).
 * @param content_y Výstup: výška obsahu seznamu v px (ContentSize.y).
 * @param err_h     Výstup: výška jednoho řádku malého písma chyby v px.
 */
static void unsaved_list_metrics ( const char *err, float *size_y, float *content_y, float *err_h )
{
    st_TEST_CTX ctx;
    const char *items[1] = { "C:/mz800/disks/cpmsd.dsk" };
    const char *errors[1] = { err };
    bool open = true;
    float line_h = 0.0f;
    auto body = [&] () {
        (void) mzdisk_dlg_unsaved ( "unsaved_err", &open, "Unsaved Changes", "1 disk has unsaved changes.",
                                    items, errors, 1, "Don't Save##test_ds", "Save All##test_save", NULL );
        ImGui::PushFont ( NULL, UI_FONT_SMALL );
        line_h = ImGui::GetTextLineHeight ();
        ImGui::PopFont ();
    };
    for ( int i = 0; i < TEST_SETTLE_FRAMES; i++ ) run_frame ( ImGuiKey_None, body );
    *size_y = -1.0f;
    *content_y = 0.0f;
    for ( ImGuiWindow *w : GImGui->Windows ) {
        if ( ( w->Flags & ImGuiWindowFlags_ChildWindow ) && strstr ( w->Name, "##dlg_unsaved_list" ) ) {
            *size_y = w->Size.y;
            *content_y = w->ContentSize.y;
        }
    }
    *err_h = line_h;
    ctx.destroy ();
}


/**
 * @brief Seznam modálu Unsaved Changes pojme víceřádkovou chybu (bug 009, I2).
 *
 * Chyba uložení s cestou obnovovací kopie má několik řádků a dlouhá cesta
 * se zalomí na šířku seznamu; výška seznamu musí růst s počtem řádků chyby
 * a obsah se musí vejít bez ořezu (seznam s jednou položkou nemá posuvník).
 */
static int test_dlg_unsaved_list_multiline_error ( void )
{
    float h1 = 0.0f, c1 = 0.0f, h4 = 0.0f, c4 = 0.0f, err_h = 0.0f;
    unsaved_list_metrics ( "Save failed: Driver error", &h1, &c1, &err_h );
    unsaved_list_metrics ( "Save failed: Driver error (writing the image file: No space left on device)\n\n"
                           "A complete copy of the modified image was saved to:\n"
                           "C:/Users/someone/Documents/mz800/disks/archive/very/long/directory/name/"
                           "cpmsd.rescue-20261211-101111.dsk",
                           &h4, &c4, &err_h );
    TEST_ASSERT ( h1 > 0.0f, "list child window found (single-line error)" );
    TEST_ASSERT ( h4 > 0.0f, "list child window found (multi-line error)" );
    TEST_ASSERT ( h4 >= h1 + 3.0f * err_h - 0.5f, "list grows by at least three error lines" );
    TEST_ASSERT ( c1 <= h1 + 0.5f, "single-line error fits the list" );
    TEST_ASSERT ( c4 <= h4 + 0.5f, "multi-line error fits the list without clipping" );
    return 0;
}


/** @brief Modály vrstvy s destruktivním tlačítkem, které se mohou otevřít hned po sobě ve dvou oknech. */
typedef enum en_CHAIN_DLG {
    CHAIN_CHANGED = 0,  /**< Soubor změněný na disku (Overwrite). */
    CHAIN_UNSAVED,      /**< Neuložené změny a #41 Hexdumpu (Don't Save, Discard). */
    CHAIN_CONFIRM,      /**< Destruktivní potvrzení (Reload, Format...). */
    CHAIN_LIST,         /**< Potvrzení se seznamem (Delete). */
    CHAIN_EXISTS,       /**< Kolize jména (Overwrite). */
    CHAIN_LOSS,         /**< Ztráty při přesunu (Move anyway). */
    CHAIN_COUNT         /**< Počet modálů. */
} en_CHAIN_DLG;


/**
 * @brief Zavolá modál @p which se stejným ID v každém okně.
 * @param which Modál.
 * @param open  Řídicí příznak okna.
 * @return -1 = bez odpovědi, 1 = destruktivní tlačítko, 0 = jiná odpověď.
 */
static int chain_dialog ( en_CHAIN_DLG which, bool *open )
{
    static bool apply_all = false;
    const char *items[1] = { "KEYB.COM" };
    const char *details[1] = { "Time" };
    int r = -1, danger = 1;
    switch ( which ) {
        case CHAIN_CHANGED:
            r = mzdisk_dlg_file_changed ( "chain", open, "cpmsd.dsk", false );
            danger = MZDISK_DLG_CHANGED_OVERWRITE;
            break;
        case CHAIN_UNSAVED:
            r = mzdisk_dlg_unsaved ( "chain", open, "Unsaved Changes", "Text", NULL, NULL, 0, "Don't Save##chain_ds",
                                     "Save##chain_s", NULL );
            danger = MZDISK_DLG_UNSAVED_DISCARD;
            break;
        case CHAIN_CONFIRM: {
            const st_MZDISK_DLG_CONFIRM c = confirm_spec ( true );
            r = mzdisk_dlg_confirm ( "chain", open, &c );
            break;
        }
        case CHAIN_LIST:
            r = mzdisk_dlg_confirm_list ( "chain", open, "Delete 1 file?", items, 1, "Delete##chain_del" );
            break;
        case CHAIN_EXISTS:
            r = mzdisk_dlg_file_exists ( "chain", open, "KEYB.COM", NULL, &apply_all );
            danger = MZDISK_DLG_DUP_OVERWRITE;
            break;
        default:
            r = mzdisk_dlg_move_loss ( "chain", open, "Text", items, details, 1, NULL, true );
            danger = MZDISK_DLG_LOSS_MOVE;
            break;
    }
    return ( r == -1 ) ? -1 : ( r == danger ? 1 : 0 );
}


/**
 * @brief Dvě okna, která se ptají po sobě: odpověď prvního otevře dotaz druhého ještě v témže snímku.
 *
 * @invariant open[1] nastaví až odpověď prvního okna (jako fronta dotazů při ukončení).
 */
typedef struct st_CHAIN {
    en_CHAIN_DLG which; /**< Modál obou oken. */
    bool open[2];       /**< Řídicí příznaky. */
    int result[2];      /**< Poslední odpověď okna (chain_dialog()); -1 = žádná. */
} st_CHAIN;


/**
 * @brief Jeden snímek dvou oken s dotazy.
 * @param c     Stav dotazů.
 * @param key   Klávesa.
 * @param press 1 = stisknout, -1 = pustit, 0 = beze změny.
 */
static void chain_frame ( st_CHAIN *c, ImGuiKey key, int press )
{
    ImGuiIO &io = ImGui::GetIO ();
    if ( press ) io.AddKeyEvent ( key, press > 0 );
    run_frame_raw ( ImGuiKey_None, [&] () {
        for ( int i = 0; i < 2; i++ ) {
            ImGui::SetNextWindowPos ( ImVec2 ( 100.0f + 500.0f * (float) i, 200.0f ), ImGuiCond_FirstUseEver );
            ImGui::SetNextWindowSize ( ImVec2 ( 400.0f, 300.0f ) );
            ImGui::Begin ( i ? "window_b" : "window_a", NULL, ImGuiWindowFlags_NoSavedSettings );
            const int r = chain_dialog ( c->which, &c->open[i] );
            if ( r != -1 ) c->result[i] = r;
            if ( r != -1 && i == 0 ) c->open[1] = true;
            ImGui::End ();
        }
    } );
}


/**
 * @brief Klávesa, která potvrdí destruktivní tlačítko v jednom okně, nesmí rozhodnout dotaz dalšího okna.
 *
 * Všechny modály vrstvy mají v obou oknech stejné ID (stejné okno ImGui
 * a stejná ID tlačítek). Klávesa zůstane stisknutá přes víc snímků jako
 * u člověka. Druhý dotaz musí zůstat otevřený, bez odpovědi a s výchozím
 * fokusem (Cancel, u neuložených změn Save).
 */
static int test_dlg_chain_key_answers_one ( void )
{
    static const ImGuiKey keys[2] = { ImGuiKey_Space, ImGuiKey_Enter };
    int bad = 0;
    for ( int w = 0; w < CHAIN_COUNT; w++ ) {
        for ( int k = 0; k < 2; k++ ) {
            st_TEST_CTX ctx;
            st_CHAIN c = { (en_CHAIN_DLG) w, { true, false }, { -1, -1 } };
            for ( int i = 0; i < TEST_GUARD_FRAMES; i++ ) chain_frame ( &c, keys[k], 0 );
            /* z výchozího fokusu na destruktivní tlačítko: neuložené změny mají fokus vpravo na Save */
            const bool unsaved = ( w == CHAIN_UNSAVED );
            const int arrows = ( w == CHAIN_EXISTS ) ? 3 : ( w == CHAIN_CHANGED || w == CHAIN_LOSS ) ? 2 : 1;
            const ImGuiKey arrow = unsaved ? ImGuiKey_LeftArrow : ImGuiKey_RightArrow;
            const ImGuiID focus_default = GImGui->NavId;
            for ( int i = 0; i < arrows; i++ ) {
                chain_frame ( &c, arrow, 1 );
                chain_frame ( &c, arrow, -1 );
            }
            chain_frame ( &c, keys[k], 1 );
            for ( int i = 0; i < 5; i++ ) chain_frame ( &c, keys[k], 0 );
            chain_frame ( &c, keys[k], -1 );
            for ( int i = 0; i < TEST_GUARD_FRAMES; i++ ) chain_frame ( &c, keys[k], 0 );
            const bool focus_ok = focus_default != 0 && GImGui->NavId == focus_default;
            const bool shown = mzdisk_dlg_modal_busy ();
            if ( c.result[0] != 1 || c.result[1] != -1 || !c.open[1] || !shown || !focus_ok ) {
                printf ( "  dialog %d, %s: first %d, second %d, open %d, shown %d, default focus %d\n", w,
                         k ? "Enter" : "Space", c.result[0], c.result[1], c.open[1], shown, focus_ok );
                bad++;
            }
        }
    }
    TEST_ASSERT_EQ_INT ( bad, 0 );
    return 0;
}


/**
 * @brief Overwrite v dotazu na změněný soubor neplatí prvních 0,5 s po otevření, Cancel a Save As... hned.
 *
 * Čas se bere ze snímků ImGui. Kliká se myší na střed tlačítka; dlouhý
 * snímek hned po otevření (pomalý disk) se do půl sekundy nepočítá.
 */
static int test_dlg_file_changed_overwrite_delay ( void )
{
    int result[5] = { -1, -1, -1, -1, -1 };
    for ( int n = 0; n < 5; n++ ) {
        st_TEST_CTX ctx;
        bool open = true;
        int r = -1;
        auto frame = [&] ( float dt ) {
            s_frame_dt = dt;
            run_frame ( ImGuiKey_None, [&] () {
                const int x = mzdisk_dlg_file_changed ( "delay", &open, "cpmsd.dsk", false );
                if ( x != -1 ) r = x;
            } );
            s_frame_dt = 1.0f / 60.0f;
        };
        frame ( 1.0f / 60.0f );
        frame ( n == 4 ? 2.0f : 1.0f / 60.0f );
        for ( int i = 0; i < 3; i++ ) frame ( 1.0f / 60.0f );
        /* 0, 4: Overwrite hned, 1: Cancel hned, 2: Save As hned, 3: Overwrite po půl sekundě */
        if ( n == 3 ) {
            for ( int i = 0; i < TEST_GUARD_FRAMES; i++ ) frame ( 1.0f / 60.0f );
        }
        const ImGuiWindow *w = ImGui::FindWindowByName ( "File changed on disk###delay" );
        TEST_ASSERT_NOT_NULL ( w );
        /* tři stejně široká tlačítka patičky přes celou šířku těla */
        const int idx = ( n == 1 ) ? 0 : ( n == 2 ) ? 1 : 2;
        const float bw = ( w->Size.x - 2.0f * ui_px ( UI_WINDOW_PAD ) ) / 3.0f;
        const float hit = w->Pos.x + ui_px ( UI_WINDOW_PAD ) + bw * ( (float) idx + 0.5f );
        const float y = w->Pos.y + w->Size.y - ui_px ( UI_WINDOW_PAD ) - ui_px ( UI_CONTROL_H ) * 0.5f;
        ImGuiIO &io = ImGui::GetIO ();
        io.AddMousePosEvent ( hit, y );
        frame ( 1.0f / 60.0f );
        io.AddMouseButtonEvent ( 0, true );
        frame ( 1.0f / 60.0f );
        io.AddMouseButtonEvent ( 0, false );
        frame ( 1.0f / 60.0f );
        result[n] = r;
        ctx.destroy ();
    }
    TEST_ASSERT_EQ_INT ( result[0], MZDISK_DLG_CHANGED_PENDING );
    TEST_ASSERT_EQ_INT ( result[1], MZDISK_DLG_CHANGED_CANCEL );
    TEST_ASSERT_EQ_INT ( result[2], MZDISK_DLG_CHANGED_SAVE_AS );
    TEST_ASSERT_EQ_INT ( result[3], MZDISK_DLG_CHANGED_OVERWRITE );
    TEST_ASSERT_EQ_INT ( result[4], MZDISK_DLG_CHANGED_PENDING );
    return 0;
}


int main ( void )
{
    RUN_TEST ( test_dlg_confirm_destructive_enter_cancels );
    RUN_TEST ( test_dlg_confirm_safe_enter_confirms );
    RUN_TEST ( test_dlg_confirm_esc_cancels );
    RUN_TEST ( test_dlg_confirm_opened_by_esc_stays );
    RUN_TEST ( test_dlg_list_enter_cancels );
    RUN_TEST ( test_dlg_move_loss_keys );
    RUN_TEST ( test_dlg_file_changed_keys );
    RUN_TEST ( test_dlg_exists_enter_cancels );
    RUN_TEST ( test_dlg_exists_resets_apply_all );
    RUN_TEST ( test_dlg_exists_no_overwrite_enter_cancels );
    RUN_TEST ( test_dlg_unsaved_enter_saves );
    RUN_TEST ( test_dlg_form_submit );
    RUN_TEST ( test_dlg_form_esc_cancels );
    RUN_TEST ( test_dlg_form_danger_enter_cancels );
    RUN_TEST ( test_dlg_form_danger_esc_cancels );
    RUN_TEST ( test_dlg_form_esc_closes_popup_first );
    RUN_TEST ( test_dlg_message_waits );
    RUN_TEST ( test_dlg_error_enter_closes );
    RUN_TEST ( test_dlg_centered_over_caller );
    RUN_TEST ( test_dlg_second_modal_waits );
    RUN_TEST ( test_dlg_focus_returns_to_host );
    RUN_TEST ( test_dlg_focus_activates_os_window );
    RUN_TEST ( test_dlg_main_window_regains_focus );
    RUN_TEST ( test_dlg_hidden_window_keeps_modal );
    RUN_TEST ( test_dlg_focus_keeps_tool_window );
    RUN_TEST ( test_dlg_enter_on_hidden_danger_focus );
    RUN_TEST ( test_dlg_error_lost_keeps_error );
    RUN_TEST ( test_dlg_unsaved_list_multiline_error );
    RUN_TEST ( test_dlg_chain_key_answers_one );
    RUN_TEST ( test_dlg_file_changed_overwrite_delay );
    TEST_SUMMARY ();
}
