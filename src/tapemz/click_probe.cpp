/**
 * @file click_probe.cpp
 * @brief Sonda UI pro externí harness GUI: háčky ImGui Test Engine a zápis prvků snímku do JSON.
 *
 * Kompiluje se jen ve zvláštním buildu s `TAPEMZ_CLICK_PROBE` (a `IMGUI_ENABLE_TEST_ENGINE`
 * pro knihovnu imgui). Formát výstupu (jeden objekt JSON na soubor, přepíše se při každém
 * vyžádání, viz níže):
 *
 * - `frame`: ImGui::GetFrameCount() zapsaného snímku (roste, harness podle něj čeká
 *   na nové snímky po vstupu).
 * - `io`: `want_text_input`, `want_capture_keyboard`, `mouse` (poloha myši v souřadnicích ImGui,
 *   `null` mimo okna),
 *   `nav_window` (okno s fokusem), `nav_id` (prvek s fokusem klávesnice, 0 = žádný) a `nav_visible`
 *   (kurzor navigace je vidět, jen tehdy mezerník a Enter tisknou prvek), `hovered_id`, `active_id`,
 *   `input_text` (rozepsaný text aktivního textového pole, `null` bez něj),
 *   `mouse_down` (levé tlačítko),
 *   `mouse_viewport` (ID viewportu pod myší), `drag_active` a `drag_payload` (typ payloadu tahu).
 * - `popups`: jména oken otevřených popupů a modálů (zásobník OpenPopupStack).
 * - `viewports`: `id`, `pos`, `size`, `hwnd` (číslo HWND na Windows, číslo okna X11 pod ovladačem x11,
 *   jinak 0), `focused`, `minimized`.
 * - `windows`: aktivní okna: `name`, `pos`, `size`, `viewport`, `modal`, `popup`, `child`,
 *   `focused`, `collapsed`.
 * - `items`: `id`, `label` (syrový, i s částí za `##`), `win`, `rect` [x0, y0, x1, y1],
 *   `vis` (průnik s ořezem okna), `disabled`, `status` (ImGuiItemStatusFlags).
 * - `texts`: každý vykreslený text (ImDrawList::AddText, odchylka TapeMZ v imgui_draw.cpp):
 *   `t`, `win` (okno podle draw listu, `##fg_<viewport>`/`##bg_<viewport>`), `rect`, `vis`.
 *
 * Soubor se zapisuje jen na vyžádání: harness vytvoří `<cesta>.req`. Sonda ho na konci snímku
 * uvidí a zapne sběr (háčky prvků a textů do té doby nic nedělají), sebere celý následující
 * snímek, na jeho konci požadavek smaže a stav zapíše. Požadavek se maže před zápisem, takže
 * nový `.req` vytvořený harnessem během zápisu se neztratí; nepovedený zápis se zopakuje
 * v dalším snímku.
 *
 * Harness může vytvořením `<cesta>.drop` poslat i puštění souborů ze systému (probe_system_drop()).
 *
 * Souřadnice jsou souřadnice ImGui (s viewporty = plocha SDL) zaokrouhlené na celá čísla;
 * převod na pixely okna dělá harness podle `viewports`.
 */

#ifdef TAPEMZ_CLICK_PROBE

#include "click_probe.h"

#include <cfloat>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include <SDL3/SDL.h>

#include <imgui.h>
#include <imgui_internal.h>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

/**
 * @brief Jeden prvek UI zaznamenaný v aktuálním snímku.
 *
 * Invariant: `id` != 0; `label` je prázdný, dokud ImGui nezavolá ItemInfo.
 */
struct ProbeItem {
    ImGuiID id;              /**< ID prvku ImGui. */
    std::string label;       /**< Syrový popisek z ItemInfo (může obsahovat `##`). */
    std::string window;      /**< Jméno okna, ve kterém byl prvek přidán. */
    ImRect rect;             /**< Obdélník prvku v souřadnicích ImGui. */
    bool visible;            /**< Obdélník se protíná s ořezem okna. */
    bool disabled;           /**< Prvek je zakázaný (ImGuiItemFlags_Disabled). */
    ImGuiItemStatusFlags status; /**< Stavové příznaky (Checked, Opened, ...). */
};

/**
 * @brief Jeden vykreslený text (volání ImDrawList::AddText) v aktuálním snímku.
 *
 * Invariant: `rect` je obdélník textu spočítaný fontem (víc řádků = výška všech řádků);
 * `clip` je ořez platný při kreslení.
 */
struct ProbeText {
    const ImDrawList *dl;    /**< Draw list, do kterého se text kreslil (k němu se dohledá okno). */
    std::string text;        /**< Text v UTF-8. */
    ImRect rect;             /**< Obdélník textu v souřadnicích ImGui. */
    ImRect clip;             /**< Ořez při kreslení. */
};

/** @brief Texty aktuálního snímku v pořadí kreslení. */
std::vector<ProbeText> g_texts;

/** @brief Prvky aktuálního snímku v pořadí přidání. */
std::vector<ProbeItem> g_items;
/** @brief Index posledního prvku s daným ID v g_items (pro ItemInfo). */
std::unordered_map<ImGuiID, size_t> g_index;
/** @brief Popisky naposledy viděné podle ID (pro ImGuiTestEngine_FindItemDebugLabel). */
std::unordered_map<ImGuiID, std::string> g_labels;
/** @brief Cílový soubor; prázdný = sonda vypnutá. */
std::string g_path;
/**
 * @brief Sběr běží: harness požádal o stav (`.req`), aktuální snímek se zaznamenává.
 *
 * Invariant: bez `g_armed` jsou g_items, g_index, g_texts a g_labels prázdné a háčky hned vrací.
 */
bool g_armed = false;

/**
 * @brief Kontrola duplicitních ID: soubor, do kterého se kolize připisují. Prázdný = kontrola vypnutá.
 *
 * ImGui stejnou chybu hlásí ("visible items with conflicting ID"), ale až při najetí myší na jeden z prvků.
 */
std::string g_id_log;

/** @brief První výskyt ID v aktuálním snímku. */
struct FirstItem {
    ImRect rect;        /**< Obdélník prvku. */
    std::string window; /**< Okno, ve kterém vznikl. */
};

/** @brief Kolize nalezená v aktuálním snímku, čeká na popisek. */
struct Conflict {
    ImGuiID id;         /**< Společné ID. */
    ImRect first;       /**< Obdélník prvního prvku. */
    ImRect second;      /**< Obdélník druhého prvku. */
    std::string window; /**< Okno druhého prvku. */
};

/** @brief Prvky snímku g_id_frame podle ID. */
std::unordered_map<ImGuiID, FirstItem> g_id_first;
/** @brief Kolize snímku g_id_frame. */
std::vector<Conflict> g_id_conflicts;
/** @brief Popisky prvků podle ID, jen pro hlášení kolizí. */
std::unordered_map<ImGuiID, std::string> g_id_labels;
/** @brief ID, která už jsou v souboru; každé se hlásí jednou za běh. */
std::unordered_map<ImGuiID, bool> g_id_reported;
/** @brief Snímek, ke kterému patří g_id_first a g_id_conflicts. */
int g_id_frame = -1;

/**
 * @brief Délka platné sekvence UTF-8 na začátku řetězce.
 *
 * @param p Ukazatel na první bajt sekvence (bajt >= 0x80).
 * @return Délka 2 až 4 pro platnou sekvenci (bez přesahů, náhradníků a hodnot nad U+10FFFF),
 *         0 pro neplatnou.
 */
int utf8_seq_len ( const unsigned char *p )
{
    int n;
    unsigned int cp;
    if ( p[0] >= 0xC2 && p[0] <= 0xDF ) { n = 2; cp = p[0] & 0x1F; }
    else if ( p[0] >= 0xE0 && p[0] <= 0xEF ) { n = 3; cp = p[0] & 0x0F; }
    else if ( p[0] >= 0xF0 && p[0] <= 0xF4 ) { n = 4; cp = p[0] & 0x07; }
    else return 0;
    for ( int i = 1; i < n; i++ ) {
        if ( ( p[i] & 0xC0 ) != 0x80 ) return 0;
        cp = ( cp << 6 ) | ( p[i] & 0x3F );
    }
    if ( ( n == 3 && cp < 0x800 ) || ( n == 4 && ( cp < 0x10000 || cp > 0x10FFFF ) ) ) return 0;
    if ( cp >= 0xD800 && cp <= 0xDFFF ) return 0;
    return n;
}

/**
 * @brief Připojí řetězec jako literál JSON (uvozovky, zpětná lomítka, řídicí znaky).
 *
 * Neplatné bajty UTF-8 (např. řetězec oříznutý uprostřed sekvence) nahradí U+FFFD, aby
 * výstup šel vždy přečíst striktním dekodérem UTF-8.
 *
 * @param out Výstupní buffer.
 * @param s Řetězec v UTF-8; NULL se zapíše jako prázdný řetězec.
 */
void json_str ( std::string &out, const char *s )
{
    out += '"';
    for ( const unsigned char *p = (const unsigned char *) ( s ? s : "" ); *p; ) {
        const unsigned char c = *p;
        if ( c == '"' || c == '\\' ) {
            out += '\\';
            out += (char) c;
            p++;
        } else if ( c < 0x20 ) {
            char buf[8];
            snprintf ( buf, sizeof ( buf ), "\\u%04x", c );
            out += buf;
            p++;
        } else if ( c < 0x80 ) {
            out += (char) c;
            p++;
        } else {
            const int n = utf8_seq_len ( p );
            if ( n == 0 ) {
                out += "\\ufffd";
                p++;
            } else {
                out.append ( (const char *) p, (size_t) n );
                p += n;
            }
        }
    }
    out += '"';
}

/**
 * @brief Připojí formátovaný text (printf) do bufferu.
 *
 * @param out Výstupní buffer.
 * @param fmt Formát printf.
 */
void appendf ( std::string &out, const char *fmt, ... )
{
    char buf[256];
    va_list ap;
    va_start ( ap, fmt );
    vsnprintf ( buf, sizeof ( buf ), fmt, ap );
    va_end ( ap );
    out += buf;
}

/**
 * @brief Zaokrouhlí souřadnici ImGui na celé číslo pro JSON.
 *
 * Celá čísla místo `%f`: aplikace nastavuje lokalizaci (setlocale), v češtině by printf
 * psal desetinnou čárku a JSON by nebyl platný.
 *
 * @param v Souřadnice v souřadnicích ImGui.
 * @return Nejbližší celé číslo.
 */
int px ( float v )
{
    return (int) ( v < 0.0f ? v - 0.5f : v + 0.5f );
}

/**
 * @brief Číslo okna systému pro harness.
 *
 * @param v Viewport ImGui.
 * @return HWND na Windows, číslo okna X11 pod ovladačem x11, jinak 0.
 */
unsigned long long native_window ( const ImGuiViewportP *v )
{
#ifdef _WIN32
    return (unsigned long long) (uintptr_t) v->PlatformHandleRaw;
#else
    SDL_Window *w = SDL_GetWindowFromID ( (SDL_WindowID) (intptr_t) v->PlatformHandle );
    if ( w == nullptr ) return 0;
    return (unsigned long long) SDL_GetNumberProperty ( SDL_GetWindowProperties ( w ),
                                                        SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0 );
#endif
}

/**
 * @brief Zapíše obsah do cílového souboru přes dočasný soubor a atomickou náhradu.
 *
 * @param data Obsah souboru.
 * @return true při úspěchu; false, když zápis nebo náhrada selhaly (snímek se přeskočí).
 */
bool write_atomic ( const std::string &data )
{
    const std::string tmp = g_path + ".tmp";
    FILE *f = fopen ( tmp.c_str (), "wb" );
    if ( !f ) return false;
    const bool ok = fwrite ( data.data (), 1, data.size (), f ) == data.size ();
    if ( fclose ( f ) != 0 || !ok ) return false;
#ifdef _WIN32
    return MoveFileExA ( tmp.c_str (), g_path.c_str (), MOVEFILE_REPLACE_EXISTING ) != 0;
#else
    return rename ( tmp.c_str (), g_path.c_str () ) == 0;
#endif
}

/**
 * @brief Zapíše kolize dokončeného snímku a připraví další.
 *
 * Řádek má tvar "<okno> | <popisek> | x,y | x,y" (levé horní rohy obou prvků) a připíše se najednou, takže
 * soubor smí sdílet víc procesů.
 */
void id_check_flush ( void )
{
    for ( const Conflict &c : g_id_conflicts ) {
        if ( g_id_reported[c.id] ) continue;
        g_id_reported[c.id] = true;
        std::string line = c.window + " | " + g_id_labels[c.id];
        appendf ( line, " | %d,%d | %d,%d\n", px ( c.first.Min.x ), px ( c.first.Min.y ),
                  px ( c.second.Min.x ), px ( c.second.Min.y ) );
        FILE *f = fopen ( g_id_log.c_str (), "ab" );
        if ( f == nullptr ) continue;
        fwrite ( line.data (), 1, line.size (), f );
        fclose ( f );
    }
    g_id_conflicts.clear ();
    g_id_first.clear ();
}

/**
 * @brief Porovná prvek s dosavadními prvky snímku.
 *
 * Týž obdélník není kolize (okno otevřené znovu přes Begin()), prvky s ImGuiItemFlags_AllowDuplicateId se
 * vynechávají stejně jako v ImGui.
 *
 * @param ctx Kontext ImGui. @param id Nenulové ID prvku. @param bb Jeho obdélník. @param flags Příznaky prvku.
 */
void id_check_item ( const ImGuiContext *ctx, ImGuiID id, const ImRect &bb, ImGuiItemFlags flags )
{
    if ( flags & ImGuiItemFlags_AllowDuplicateId ) return;
    if ( g_id_frame != ctx->FrameCount ) {
        id_check_flush ();
        g_id_frame = ctx->FrameCount;
    }
    const char *window = ctx->CurrentWindow ? ctx->CurrentWindow->Name : "";
    const auto added = g_id_first.emplace ( id, FirstItem { bb, window } );
    const ImRect &first = added.first->second.rect;
    if ( added.second || ( first.Min.x == bb.Min.x && first.Min.y == bb.Min.y && first.Max.x == bb.Max.x &&
                           first.Max.y == bb.Max.y ) ) return;
    g_id_conflicts.push_back ( { id, first, bb, window } );
}

} // namespace


/* --- háčky ImGui Test Engine (deklarace v imgui_internal.h) --- */

/**
 * @brief Háček ImGui: prvek s ID a obdélníkem byl přidán do aktuálního okna.
 *
 * @param ctx Kontext ImGui.
 * @param id ID prvku (0 se ignoruje).
 * @param bb Obdélník prvku.
 * @param item_data Data posledního prvku (příznaky), může být NULL.
 */
void ImGuiTestEngineHook_ItemAdd ( ImGuiContext *ctx, ImGuiID id, const ImRect &bb, const ImGuiLastItemData *item_data )
{
    if ( id == 0 ) return;
    // Bez dat prvku volá háček ButtonBehavior() podruhé pro prvek, který už prošel ItemAdd().
    if ( !g_id_log.empty () && item_data != nullptr ) id_check_item ( ctx, id, bb, item_data->ItemFlags );
    if ( !g_armed ) return;
    ImGuiWindow *w = ctx->CurrentWindow;
    ProbeItem it;
    it.id = id;
    it.window = w ? w->Name : "";
    it.rect = bb;
    it.visible = w ? bb.Overlaps ( w->ClipRect ) : true;
    it.disabled = item_data ? ( item_data->ItemFlags & ImGuiItemFlags_Disabled ) != 0
                            : ( ctx->CurrentItemFlags & ImGuiItemFlags_Disabled ) != 0;
    it.status = item_data ? item_data->StatusFlags : 0;
    g_index[id] = g_items.size ();
    g_items.push_back ( it );
}


/**
 * @brief Háček ImGui: popisek a stavové příznaky prvku.
 *
 * Doplní popisek k poslednímu prvku se stejným ID v tomto snímku; bez něj prvek
 * založí bez obdélníku (nulový rect, vis = false).
 *
 * @param ctx Kontext ImGui.
 * @param id ID prvku.
 * @param label Popisek (platí jen během volání, kopíruje se).
 * @param flags Stavové příznaky ImGuiItemStatusFlags.
 */
void ImGuiTestEngineHook_ItemInfo ( ImGuiContext *ctx, ImGuiID id, const char *label, ImGuiItemStatusFlags flags )
{
    if ( id == 0 ) return;
    const char *l = label ? label : "";
    if ( !g_id_log.empty () && *l ) g_id_labels[id] = l;
    if ( !g_armed ) return;
    g_labels[id] = l;
    auto f = g_index.find ( id );
    if ( f == g_index.end () ) {
        ProbeItem it;
        it.id = id;
        it.window = ctx->CurrentWindow ? ctx->CurrentWindow->Name : "";
        it.rect = ImRect ( 0, 0, 0, 0 );
        it.visible = false;
        it.disabled = false;
        it.status = 0;
        g_index[id] = g_items.size ();
        g_items.push_back ( it );
        f = g_index.find ( id );
    }
    ProbeItem &it = g_items[f->second];
    it.label = l;
    it.status |= flags;
}


/**
 * @brief Háček ImGui: záznam do logu Test Engine (sonda ho zahazuje).
 *
 * @param ctx Kontext ImGui.
 * @param fmt Formát printf.
 */
void ImGuiTestEngineHook_Log ( ImGuiContext *ctx, const char *fmt, ... )
{
    (void) ctx;
    (void) fmt;
}


/**
 * @brief Háček ImGui: popisek prvku pro ladicí nástroje (ID Stack Tool).
 *
 * Popisky se sbírají jen ve vyžádaném snímku; jinak vrací NULL (ladicí nástroj pak ukáže jen ID).
 *
 * @param ctx Kontext ImGui.
 * @param id ID prvku.
 * @return Naposledy viděný popisek, nebo NULL.
 */
const char *ImGuiTestEngine_FindItemDebugLabel ( ImGuiContext *ctx, ImGuiID id )
{
    (void) ctx;
    auto f = g_labels.find ( id );
    return f == g_labels.end () ? nullptr : f->second.c_str ();
}


/**
 * @brief Háček z ImDrawList::AddText (odchylka TapeMZ ve vendorované kopii ImGui).
 *
 * Zaznamená text a jeho obdélník pro harness; nic nekreslí ani nemění.
 *
 * @param dl Draw list.
 * @param font Font (nenulový, AddText ho doplní před voláním).
 * @param font_size Velikost písma.
 * @param pos Levý horní roh textu.
 * @param clip_rect Ořez (x0, y0, x1, y1).
 * @param text_begin Začátek textu.
 * @param text_end Konec textu, nebo NULL (do nuly).
 * @param wrap_width Šířka zalomení (0 = bez zalomení).
 */
void click_probe_text ( const ImDrawList *dl, ImFont *font, float font_size, const ImVec2 &pos, const ImVec4 &clip_rect,
                     const char *text_begin, const char *text_end, float wrap_width )
{
    if ( !g_armed || font == nullptr || text_begin == nullptr ) return;
    if ( text_end == nullptr ) text_end = text_begin + strlen ( text_begin );
    const ImVec2 sz = font->CalcTextSizeA ( font_size, FLT_MAX, wrap_width, text_begin, text_end );
    ProbeText t;
    t.dl = dl;
    t.text.assign ( text_begin, text_end );
    t.rect = ImRect ( pos, ImVec2 ( pos.x + sz.x, pos.y + sz.y ) );
    t.clip = ImRect ( clip_rect.x, clip_rect.y, clip_rect.z, clip_rect.w );
    g_texts.push_back ( std::move ( t ) );
}


/* --- veřejné API sondy --- */

void click_probe_init ( void )
{
    const char *ids = getenv ( "GUI_ID_LOG" );
    if ( ids != nullptr && *ids != '\0' ) {
        g_id_log = ids;
        ImGui::GetCurrentContext ()->TestEngineHookItems = true;
    }
    const char *p = getenv ( "TAPEMZ_CLICK_PROBE_FILE" );
    if ( p == nullptr || *p == '\0' ) return;
    g_path = p;
    fprintf ( stderr, "UI probe: writing %s\n", p );
}


/**
 * @brief Zapne nebo vypne sběr a vyprázdní data snímku.
 *
 * @param on true = sbírat následující snímek (zapne i háčky prvků ImGui), false = nesbírat.
 */
static void probe_arm ( bool on )
{
    g_armed = on;
    ImGui::GetCurrentContext ()->TestEngineHookItems = on || !g_id_log.empty ();
    g_items.clear ();
    g_index.clear ();
    g_texts.clear ();
    if ( !on ) g_labels.clear ();
}


/**
 * @brief Na požadavek harnessu (`<cesta>.drop`) pošle události puštění souborů ze systému.
 *
 * První řádek souboru je "<ID viewportu> <x> <y>" (poloha v okně viewportu), další
 * řádky jsou cesty v UTF-8. Soubor se po přečtení smaže. Řetězce cest zůstanou
 * alokované, události je potřebují až do zpracování. ID 0 napodobí soubory puštěné
 * na ikonu programu v macOS: bez okna a každý s vlastním začátkem a koncem.
 */
static void probe_system_drop ( void )
{
    const std::string name = g_path + ".drop";
    FILE *f = fopen ( name.c_str (), "rb" );
    if ( f == nullptr ) return;
    char line[2048];
    unsigned id = 0;
    SDL_Event ev;
    SDL_zero ( ev );
    if ( fgets ( line, sizeof ( line ), f ) != nullptr && sscanf ( line, "%u %f %f", &id, &ev.drop.x, &ev.drop.y ) == 3 ) {
        const ImGuiViewport *vp = ImGui::FindViewportByID ( (ImGuiID) id );
        if ( vp != nullptr ) ev.drop.windowID = (SDL_WindowID) (intptr_t) vp->PlatformHandle;
        ev.type = SDL_EVENT_DROP_BEGIN;
        SDL_PushEvent ( &ev );
        ev.type = SDL_EVENT_DROP_FILE;
        bool first = true;
        while ( fgets ( line, sizeof ( line ), f ) != nullptr ) {
            line[strcspn ( line, "\r\n" )] = '\0';
            if ( id == 0 && !first ) {
                ev.drop.data = nullptr;
                ev.type = SDL_EVENT_DROP_COMPLETE;
                SDL_PushEvent ( &ev );
                ev.type = SDL_EVENT_DROP_BEGIN;
                SDL_PushEvent ( &ev );
                ev.type = SDL_EVENT_DROP_FILE;
            }
            first = false;
            ev.drop.data = SDL_strdup ( line );
            SDL_PushEvent ( &ev );
        }
        ev.drop.data = nullptr;
        ev.type = SDL_EVENT_DROP_COMPLETE;
        SDL_PushEvent ( &ev );
    }
    fclose ( f );
    remove ( name.c_str () );
}


void click_probe_frame_end ( void )
{
    if ( g_path.empty () ) return;
    probe_system_drop ();
    const std::string req = g_path + ".req";
    if ( !g_armed ) {
        /* bez sběru jen levná kontrola požadavku; sbírat se bude následující snímek */
        FILE *rf = fopen ( req.c_str (), "rb" );
        if ( rf != nullptr ) {
            fclose ( rf );
            probe_arm ( true );
        }
        return;
    }
    ImGuiContext &g = *ImGui::GetCurrentContext ();
    const ImGuiIO &io = ImGui::GetIO ();
    std::string o;
    o.reserve ( 64 * 1024 );

    appendf ( o, "{\"frame\":%d,\"io\":{\"want_text_input\":%s,\"want_capture_keyboard\":%s,\"mouse\":",
              ImGui::GetFrameCount (), io.WantTextInput ? "true" : "false", io.WantCaptureKeyboard ? "true" : "false" );
    if ( ImGui::IsMousePosValid ( &io.MousePos ) ) appendf ( o, "[%d,%d],", px ( io.MousePos.x ), px ( io.MousePos.y ) );
    else o += "null,";
    o += "\"nav_window\":";
    json_str ( o, g.NavWindow ? g.NavWindow->Name : "" );
    appendf ( o, ",\"nav_id\":%u,\"nav_visible\":%s", g.NavId, g.NavCursorVisible ? "true" : "false" );
    appendf ( o, ",\"hovered_id\":%u,\"active_id\":%u,\"mouse_down\":%s,\"mouse_viewport\":%u",
              g.HoveredId, g.ActiveId, io.MouseDown[0] ? "true" : "false",
              g.MouseViewport ? g.MouseViewport->ID : 0u );
    o += ",\"input_text\":";
    if ( g.ActiveId != 0 && g.InputTextState.ID == g.ActiveId && g.InputTextState.TextSrc != nullptr ) {
        json_str ( o, g.InputTextState.TextSrc );
    } else {
        o += "null";
    }
    appendf ( o, ",\"drag_active\":%s,\"drag_payload\":", g.DragDropActive ? "true" : "false" );
    json_str ( o, g.DragDropActive ? g.DragDropPayload.DataType : "" );
    o += "},";

    o += "\"popups\":[";
    for ( int i = 0; i < g.OpenPopupStack.Size; i++ ) {
        if ( i ) o += ',';
        const ImGuiWindow *pw = g.OpenPopupStack[i].Window;
        json_str ( o, pw ? pw->Name : "" );
    }
    o += "],\"viewports\":[";
    for ( int i = 0; i < g.Viewports.Size; i++ ) {
        const ImGuiViewportP *v = g.Viewports[i];
        if ( i ) o += ',';
        appendf ( o, "{\"id\":%u,\"pos\":[%d,%d],\"size\":[%d,%d],\"hwnd\":%llu,\"focused\":%s,\"minimized\":%s}",
                  v->ID, px ( v->Pos.x ), px ( v->Pos.y ), px ( v->Size.x ), px ( v->Size.y ),
                  native_window ( v ),
                  ( v->Flags & ImGuiViewportFlags_IsFocused ) ? "true" : "false",
                  ( v->Flags & ImGuiViewportFlags_IsMinimized ) ? "true" : "false" );
    }
    o += "],\"windows\":[";
    bool first = true;
    for ( int i = 0; i < g.Windows.Size; i++ ) {
        const ImGuiWindow *w = g.Windows[i];
        if ( !w->WasActive || w->Hidden ) continue;
        if ( !first ) o += ',';
        first = false;
        o += "{\"name\":";
        json_str ( o, w->Name );
        appendf ( o, ",\"pos\":[%d,%d],\"size\":[%d,%d],\"viewport\":%u,\"modal\":%s,\"popup\":%s,\"child\":%s,"
                     "\"focused\":%s,\"collapsed\":%s}",
                  px ( w->Pos.x ), px ( w->Pos.y ), px ( w->Size.x ), px ( w->Size.y ), w->Viewport ? w->Viewport->ID : 0u,
                  ( w->Flags & ImGuiWindowFlags_Modal ) ? "true" : "false",
                  ( w->Flags & ImGuiWindowFlags_Popup ) ? "true" : "false",
                  ( w->Flags & ImGuiWindowFlags_ChildWindow ) ? "true" : "false",
                  ( g.NavWindow == w ) ? "true" : "false", w->Collapsed ? "true" : "false" );
    }
    o += "],\"items\":[";
    for ( size_t i = 0; i < g_items.size (); i++ ) {
        const ProbeItem &it = g_items[i];
        if ( i ) o += ',';
        appendf ( o, "{\"id\":%u,\"label\":", it.id );
        json_str ( o, it.label.c_str () );
        o += ",\"win\":";
        json_str ( o, it.window.c_str () );
        appendf ( o, ",\"rect\":[%d,%d,%d,%d],\"vis\":%s,\"disabled\":%s,\"status\":%d}",
                  px ( it.rect.Min.x ), px ( it.rect.Min.y ), px ( it.rect.Max.x ), px ( it.rect.Max.y ),
                  it.visible ? "true" : "false", it.disabled ? "true" : "false", it.status );
    }
    /* draw list -> jméno okna (texty oken) nebo popředí/pozadí viewportu */
    std::unordered_map<const ImDrawList *, std::string> dl_name;
    for ( int i = 0; i < g.Windows.Size; i++ ) dl_name[g.Windows[i]->DrawList] = g.Windows[i]->Name;
    for ( int i = 0; i < g.Viewports.Size; i++ ) {
        char nm[48];
        snprintf ( nm, sizeof ( nm ), "##bg_%u", g.Viewports[i]->ID );
        if ( g.Viewports[i]->BgFgDrawLists[0] ) dl_name[g.Viewports[i]->BgFgDrawLists[0]] = nm;
        snprintf ( nm, sizeof ( nm ), "##fg_%u", g.Viewports[i]->ID );
        if ( g.Viewports[i]->BgFgDrawLists[1] ) dl_name[g.Viewports[i]->BgFgDrawLists[1]] = nm;
    }
    o += "],\"texts\":[";
    for ( size_t i = 0; i < g_texts.size (); i++ ) {
        const ProbeText &t = g_texts[i];
        if ( i ) o += ',';
        o += "{\"t\":";
        json_str ( o, t.text.c_str () );
        o += ",\"win\":";
        auto f = dl_name.find ( t.dl );
        json_str ( o, f == dl_name.end () ? "" : f->second.c_str () );
        appendf ( o, ",\"rect\":[%d,%d,%d,%d],\"vis\":%s}",
                  px ( t.rect.Min.x ), px ( t.rect.Min.y ), px ( t.rect.Max.x ), px ( t.rect.Max.y ),
                  t.rect.Overlaps ( t.clip ) ? "true" : "false" );
    }
    o += "]}\n";

    /* požadavek smazat před zápisem: nový .req vytvořený mezitím harnessem zůstane a vyvolá další sběr */
    remove ( req.c_str () );
    if ( write_atomic ( o ) ) {
        probe_arm ( false );
    } else {
        /* zápis selhal (např. soubor drží čtenář): sbírat znovu a zkusit v dalším snímku */
        probe_arm ( true );
    }
}

#endif /* TAPEMZ_CLICK_PROBE */
