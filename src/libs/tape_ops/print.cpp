/**
 * @file print.cpp
 * @brief Tiskové HTML se štítky v milimetrech a volitelným seznamem stran.
 */
#include "print.hpp"
#include "catalog.hpp"
#include <libintl.h>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>

/** @brief Přeloží uživatelský řetězec s jediným vyhodnocením argumentu. */
#define _(s) gettext(s)

namespace tape {
namespace {

/**
 * @brief Zapíše nedůvěryhodný text pouze jako obsah uzlu HTML.
 * @param out Vypůjčený proud, výjimky při chybě zápisu jsou povoleny.
 * @param value Vypůjčený text UTF-8 z popisku, překladu nebo hlavičky.
 * @pre Zápis mezi značkami, nikdy v CSS nebo atributech.
 * @post Zvláštní znaky nahradí entitami, řídicí znaky mezerami.
 * @throws std::exception Chyba proudu nebo alokace.
 */
void escaped(std::ostream &out,const std::string &value) {
    for (unsigned char c:value) {
        if (c=='&') out<<"&amp;";
        else if (c=='<') out<<"&lt;";
        else if (c=='>') out<<"&gt;";
        else out<<(c<32 ? ' ' : (char)c);
    }
}

/**
 * @brief Zapíše seznam jedné strany ve fyzickém pořadí bez rozvinutí řízení.
 * @param out Otevřený proud HTML v těle dokumentu.
 * @param r Stabilní zdroj s platným indexem, bez přenosu vlastnictví.
 * @param jp Znaková sada jmen Sharp, true pro JP.
 * @param side Písmeno A nebo B, zadané volajícím.
 * @post Přidá tabulku s přeloženými názvy bloků a záhlavím pro opakování na další stránce.
 * @throws std::exception Chyba proudu nebo alokace.
 */
void listing(std::ostream &out,const Revision &r,bool jp,char side) {
    out<<"<section><h2>"<<side<<"</h2><table><thead><tr>";
    const char *titles[]{"#",_("Name"),"ID",_("Size"),_("Start"),_("Exec"),_("Status")};
    for (auto title:titles) {
        out<<"<th>";
        escaped(out,title);
        out<<"</th>";
    }
    out<<"</tr></thead><tbody>";
    for (unsigned i=0;i<r.doc->count;++i) {
        const auto &e=r.doc->entries[i];
        out<<"<tr><td>"<<i<<"</td><td>";
        if (e.speed) out<<"CMTSPEED";
        else if (e.header) {
            char name[69]{};
            tape_entry_name(&e,jp,name);
            escaped(out,name);
        } else if (r.doc->format==TAPE_TAP) out<<"ZX TAP";
        else if (r.doc->format==TAPE_TMZ || r.doc->format==TAPE_TZX)
            escaped(out,_(tape_format_block_name(r.doc->format,e.id)));
        out<<"</td><td>"<<std::uppercase<<std::hex<<std::setfill('0')<<std::setw(2)<<(unsigned)e.id
           <<"h</td><td>"<<std::dec<<e.size<<" B</td>";
        for (auto pos:{20,22}) {
            out<<"<td>";
            if (e.header && !e.speed) out<<std::hex<<std::setw(4)<<(e.header[pos]+256*e.header[pos+1])<<"h"<<std::dec;
            out<<"</td>";
        }
        out<<"<td>";
        escaped(out,status_text(e.status));
        out<<"</td></tr>";
    }
    out<<"</tbody></table></section>";
}

} // namespace

Bytes cassetteSheet(const Revision &first,bool jpFirst,const Revision *second,bool jpSecond,const PrintOptions &options) {
    if (options.width<40 || options.width>100 || options.height<8 || options.height>30 ||
        options.title.size()>256 || options.title.empty() || (second && options.onlyB))
        throw std::runtime_error(_("Enter a cassette title and check the label size."));
    const auto valid=[](const Revision &r) {
        return r.doc && r.doc->format!=TAPE_RAW && r.doc->format!=TAPE_WAV && r.doc->count;
    };
    if (!valid(first) || (second && !valid(*second)))
        throw std::runtime_error(_("Select a non-empty tape image for each side."));
    if (options.list && first.doc->count+(second ? second->doc->count : 0)>10000)
        throw std::runtime_error(_("Print up to 10000 entries or choose labels only."));
    std::ostringstream out;
    out.exceptions(std::ios::badbit|std::ios::failbit);
    out.imbue(std::locale::classic());
    out<<R"(<!doctype html><html><head><meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'">
<title>TapeMZ! - )";
    escaped(out,options.title);
    out<<R"(</title><style>
@page{margin:14mm}body{color:#172126;font:10pt sans-serif;margin:0}
main{max-width:180mm;margin:auto}header{break-inside:avoid}
.label{box-sizing:border-box;border:.25mm solid;display:flex;align-items:center;margin-bottom:3mm;
font:bold 11pt sans-serif;width:)"<<options.width<<"mm;height:"<<options.height<<R"(mm}
.label b{font: bold 13pt monospace;padding:0 2mm;border-right:.6mm double}
.label span{padding:0 2mm;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
h1{font-size:16pt;overflow-wrap:anywhere;border-top:.6mm solid;padding-top:3mm}
h2{font:bold 14pt monospace;margin:4mm 0 1mm}h1,h2{break-after:avoid}
table{width:100%;border-collapse:collapse;font:9pt monospace}
thead{display:table-header-group}tr{break-inside:avoid}
td,th{border-bottom:.2mm solid #9aa5a9;padding:1.2mm;text-align:left;overflow-wrap:anywhere}
th{font-family:sans-serif;border-bottom:.4mm solid}td:nth-child(4),th:nth-child(4){text-align:right;padding-right:3mm}
footer{font:bold 9pt sans-serif;margin-top:5mm;letter-spacing:1pt}
@media screen{main{padding:10mm}}
</style></head><body><main><header>)";
    char a=options.onlyB ? 'B' : 'A';
    for (int i=0;i<(second ? 2 : 1);++i) {
        out<<"<div class=\"label\"><b>"<<(i ? 'B' : a)<<"</b><span>";
        escaped(out,options.title);
        out<<"</span></div>";
    }
    out<<"</header>";
    if (options.list) {
        out<<"<h1>";
        escaped(out,options.title);
        out<<"</h1>";
        listing(out,first,jpFirst,a);
        if (second) listing(out,*second,jpSecond,'B');
    }
    out<<"<footer>TapeMZ!</footer></main></body></html>";
    auto data=out.str();
    return {data.begin(),data.end()};
}

} // namespace tape
