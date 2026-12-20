/**
 * @file local_uri.hpp
 * @brief Adresy místních souborů pro otevření přes SDL.
 */
#pragma once
#include <string>

/** @brief Sestaví URI místní cesty bez fragmentu pro správce souborů nebo prohlížeč.
 * @param path Vypůjčená cesta v UTF-8 v zápisu hostitelského systému.
 * @return Vlastněná adresa nebo prázdný řetězec pro relativní cestu či vloženou nulu.
 * @pre Na Windows běžná cesta s písmenem jednotky nebo UNC se jménem serveru a sdílení.
 * @post Bez přístupu k souborům a bez sdíleného stavu. Znaky mimo ASCII zůstávají
 * na Windows v UTF-8 pro systémovou obsluhu URI, na Unixu se kódují po bajtech.
 * @throws std::bad_alloc Při nedostatku paměti. */
inline std::string localUri(const std::string &path) {
    if (path.empty() || path.find('\0')!=std::string::npos) return {};
    std::string uri="file://";
    size_t start=0;
#ifdef _WIN32
    const auto slash=[](char c){ return c=='/' || c=='\\'; };
    if (path.size()<3) return {};
    if (slash(path[0]) && slash(path[1])) {
        const auto sep=path.find_first_of("/\\",2);
        if (sep==std::string::npos || sep==2 || sep+1==path.size() || path[2]=='?') return {};
        start=2;
    } else if (((path[0]>='A' && path[0]<='Z') || (path[0]>='a' && path[0]<='z')) &&
               path[1]==':' && slash(path[2])) uri+='/';
    else return {};
#else
    if (path.front()!='/') return {};
#endif
    constexpr char hex[]="0123456789ABCDEF";
    for (size_t i=start;i<path.size();++i) {
        unsigned char c=path[i];
#ifdef _WIN32
        if (c=='\\') c='/';
        if (c>=128) { uri+=path[i]; continue; }
#endif
        if ((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') ||
            c=='/' || c==':' || c=='-' || c=='_' || c=='.' || c=='~') uri+=char(c);
        else {
            uri+='%';
            uri+=hex[c>>4];
            uri+=hex[c&15];
        }
    }
    return uri;
}
