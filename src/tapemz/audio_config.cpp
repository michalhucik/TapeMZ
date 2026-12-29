/**
 * @file audio_config.cpp
 * @brief Uložený tvar nastavení zvukové linky.
 */
#include "audio_config.hpp"
#include <algorithm>
#include <charconv>
#include <utility>

namespace audio {
namespace {

/** @brief Ověří, že nastavené zařízení jde uložit a znovu načíst.
 * @param device Zkoumané zařízení. @return True pro neprázdný název bez znaků menších než 20h a pořadí v počtu. */
bool storable(const Endpoint &device) {
    return device.set() && device.ordinal>=0 && device.ordinal<device.count &&
           std::none_of(device.name.begin(),device.name.end(),[](unsigned char c) { return c<0x20; });
}

/** @brief Oddělí ze začátku textu číslo zakončené lomítkem.
 * @param text Zbývající vstup, při úspěchu se zkrátí za lomítko.
 * @param value Převezme číslo. @return True, když před lomítkem stojí jen desítkový zápis. */
bool field(std::string_view &text,int &value) {
    const auto slash=text.find('/');
    if (slash==std::string_view::npos) return false;
    const auto end=text.data()+slash;
    const auto result=std::from_chars(text.data(),end,value);
    if (result.ec!=std::errc{} || result.ptr!=end) return false;
    text.remove_prefix(slash+1);
    return true;
}

}

bool Endpoint::set() const { return !name.empty(); }

bool Endpoint::operator==(const Endpoint &other) const {
    return name==other.name && ordinal==other.ordinal && count==other.count;
}

bool Line::operator==(const Line &other) const {
    return out==other.out && outLevel==other.outLevel && outInvert==other.outInvert &&
           in==other.in && inInvert==other.inInvert && listen==other.listen;
}

std::string encode(const Endpoint &device) {
    if (!storable(device)) return {};
    return std::to_string(device.ordinal)+'/'+std::to_string(device.count)+'/'+device.name;
}

bool decode(std::string_view text,Endpoint &device) {
    Endpoint parsed;
    if (!text.empty()) {
        if (!field(text,parsed.ordinal) || !field(text,parsed.count)) return false;
        parsed.name=text;
        if (!storable(parsed)) return false;
    }
    device=std::move(parsed);
    return true;
}

}
