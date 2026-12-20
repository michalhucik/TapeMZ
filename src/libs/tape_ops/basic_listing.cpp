/**
 * @file basic_listing.cpp
 * @brief Délkově ohraničený převod tokenů 1Z-016 na čitelný text.
 */
#include "basic_listing.hpp"
#include <charconv>
#include <cmath>
#include <cstdio>

namespace tape {
namespace {

/** @brief Slovník 1Z-016 V1.0A podle čísel tokenů od 80h. Prázdné pozice se zobrazí číselně. */
constexpr const char *words[3][128]={
    {
        "GOTO","GOSUB","","RUN","RETURN","RESTORE","RESUME","LIST",
        "","DELETE","RENUM","AUTO","EDIT","FOR","NEXT","PRINT",
        "","INPUT","","IF","DATA","READ","DIM","REM",
        "END","STOP","CONT","CLS","","ON","LET","NEW",
        "POKE","OFF","PMODE","PSKIP","PLOT","PLINE","RLINE","PMOVE",
        "RMOVE","TRON","TROFF","INP@","DEFAULT","GET","PCOLOR","PHOME",
        "HSET","GPRINT","KEY","AXIS","LOAD","SAVE","MERGE","CHAIN",
        "CONSOLE","SEARCH","OUT@","PCIRCLE","PTEST","PAGE","WAIT","SWAP",
        "","ERROR","ELSE","USR","BYE","","","DEF",
        "","","LABEL","","","","WOPEN","CLOSE",
        "ROPEN","XOPEN","","","","DIR","","",
        "RENAME","KILL","LOCK","UNLOCK","INIT","","","",
        "TO","STEP","THEN","USING","","ALL","TAB","SPC",
        "","",".XOR",".OR",".AND",".NOT","><","<>",
        "=<","<=","=>",">=","=",">","<","+",
        "-","",".MOD","/","*","^"
    },{
        "","FSAVE","FLOAD","FCHECK","","","","",
        "","","SOUND","","NOISE","BEEP","","",
        "COLOR","","SET","RESET","LINE","BLINE","PAL","CIRCLE",
        "BOX","PAINT","POSITION","PATTERN","HCOPY","","","",
        "SYMBOL","","MUSIC","TEMPO","CURSOR","VERIFY","CLR","LIMIT",
        "","","","","","","BOOT"
    },{
        "INT","ABS","SIN","COS","TAN","LN","EXP","SQR",
        "RND","PEEK","ATN","SGN","LOG","FRAC","PAI","RAD",
        "","","","","","","","",
        "","","","","STICK","STRIG","","",
        "CHR$","STR$","HEX$","","","","","",
        "SPACE$","","","ASC","LEN","VAL","","",
        "","","","ERN","ERL","SIZE","CSRH","CSRV",
        "POSH","POSV","LEFT$","RIGHT$","MID$","","","",
        "","","","","TI$","POINT","EOF","FN"
    }
};

/** @brief Načte malé slovo z nejméně dvou dostupných bajtů.
 * @param p Zapůjčená dvojice bajtů.
 * @return Hodnota 0 až 65535 bez změny vstupu. */
unsigned word(const uint8_t *p) { return p[0]+256u*p[1]; }

/** @brief Rozvine jediný řádek. Uvnitř řetězců, komentářů a DATA nevykládá tokeny.
 * @param p Začátek obsahu za číslem.
 * @param end Pozice poslední nuly, oba ukazatele leží v témže platném těle a p nepřekračuje end.
 * @param out Výhradní text s již připraveným číslem řádku, připojí obsah.
 * @param escaped Výhradní čítač značek za celý program, přičte neznámé bajty.
 * @throws std::bad_alloc Při nedostatku paměti na výstup. */
void expand(const uint8_t *p,const uint8_t *end,std::string &out,unsigned &escaped) {
    bool quote=false,rem=false,data=false;
    while (p<end) {
        const auto c=*p++;
        bool literal=rem || quote || data;
        if (!rem && c=='"') quote=!quote;
        if (!quote && c==':') data=false;
        if (!literal && c=='\'') rem=true;
        if (c>=32 && c<127) {
            out+=char(c);
            continue;
        }
        char buf[64];
        if (!literal && (c==11 || c==17) && end-p>=2) {
            if (c==11) out+=std::to_string(word(p));
            else {
                std::snprintf(buf,sizeof buf,"$%04X",word(p));
                out+=buf;
            }
            p+=2;
            continue;
        }
        if (!literal && c==21 && end-p>=5) {
            const uint32_t fraction=(uint32_t(p[1]&127)<<24)|(uint32_t(p[2])<<16)|(p[3]<<8)|p[4];
            double n=*p ? std::ldexp(1.+fraction/2147483648.,int(*p)-129) : 0.;
            if (n && (p[1]&128)) n=-n;
            auto str=std::to_chars(buf,buf+sizeof buf,n,std::chars_format::general,9);
            out.append(buf,str.ptr);
            p+=5;
            continue;
        }
        if (!literal && c>=128) {
            const unsigned page=c==254 ? 1 : c==255 ? 2 : 0;
            const unsigned key=page && p<end ? *p : c;
            const auto token=key>=128 ? words[page][key-128] : nullptr;
            if (token && *token) {
                if (page) ++p;
                rem=c==0x97;
                data=c==0x94;
                out+=token;
                continue;
            }
            if (page && p<end && *p>=128) {
                std::snprintf(buf,sizeof buf,"{%02X}{%02X}",unsigned(c),unsigned(*p++));
                escaped+=2;
                out+=buf;
                continue;
            }
        }
        std::snprintf(buf,sizeof buf,"{%02X}",unsigned(c));
        out+=buf;
        ++escaped;
    }
}
} // namespace

BasicListing basicListing(const Revision &r) {
    if (r.selected>=r.doc->count) return {};
    const auto &e=r.doc->entries[r.selected];
    if (!e.body || !tape_entry_mzf(&e,nullptr,0) || e.header[0]!=5) return {};
    BasicListing result;
    const auto end=e.body+e.body_size;
    for (auto p=e.body;end-p>=2;) {
        const unsigned n=word(p);
        if (!n && end-p==2) return result;
        if (n<5 || n>unsigned(end-p) || p[n-1]!=0) break;
        BasicLine row{unsigned(p-r.bytes.data()),n,std::to_string(word(p+2))+" "};
        expand(p+4,p+n-1,row.text,result.escaped);
        result.lines.emplace_back(std::move(row));
        p+=n;
    }
    return {};
}

Bytes BasicListing::text() const {
    Bytes out;
    for (const auto &line:lines) {
        out.insert(out.end(),line.text.begin(),line.text.end());
        out.push_back('\n');
    }
    return out;
}

} // namespace tape
