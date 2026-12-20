/**
 * @file hex_model.cpp
 * @brief Znakové sady Hexdumpu. Kontrakty jsou v hlavičce.
 */
#include "hex_model.hpp"
#include "uikit/mz_vcode.h"
#include "uikit/mzglyphs.h"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"
#include <SDL3/SDL_stdinc.h>
#include <algorithm>

unsigned hexTarget(HexStep step,unsigned at,unsigned length,unsigned cols,unsigned rows) {
    int64_t pos=at;
    switch (step) {
        case HexStep::Left: --pos; break;
        case HexStep::Right: ++pos; break;
        case HexStep::Up: pos-=cols; break;
        case HexStep::Down: pos+=cols; break;
        case HexStep::PageUp: pos-=int64_t(cols)*rows; break;
        case HexStep::PageDown: pos+=int64_t(cols)*rows; break;
        case HexStep::RowStart: pos-=at%cols; break;
        case HexStep::RowEnd: pos+=cols-1-at%cols; break;
        case HexStep::Start: pos=0; break;
        case HexStep::End: pos=length-1; break;
    }
    return unsigned(std::clamp<int64_t>(pos,0,int64_t(length)-1));
}

void hexCharacter(HexCharset mode,uint8_t value,char (&out)[8]) {
    out[0]='.';
    out[1]=0;
    int converted=0,printable=0;
    if (mode==HexCharset::Raw) {
        if (value>=32 && value<=126) out[0]=char(value);
    } else if (mode==HexCharset::EuUtf || mode==HexCharset::JpUtf) {
        auto convert=mode==HexCharset::EuUtf ? sharpmz_eu_convert_to_UTF8 : sharpmz_jp_convert_to_UTF8;
        auto text=convert(value,&converted,&printable);
        if (converted && printable && text) SDL_strlcpy(out,text,sizeof out);
    } else if (mode==HexCharset::EuAscii || mode==HexCharset::JpAscii) {
        auto convert=mode==HexCharset::EuAscii ? sharpmz_convert_to_ASCII : sharpmz_jp_convert_to_ASCII;
        auto c=convert(value,&converted,&printable);
        if (converted && printable) out[0]=char(c);
    } else {
        const auto code=mz_vcode_from_ascii_dump(value,mode>=HexCharset::JpCg1 ? MZ_VCODE_JP : MZ_VCODE_EU);
        const auto set=en_MZGLYPHS_CHARSET(int(mode)-int(HexCharset::EuCg1));
        mzglyphs_to_utf8_buf(code,set,out);
    }
}
