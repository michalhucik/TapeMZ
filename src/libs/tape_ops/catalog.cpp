/**
 * @file catalog.cpp
 * @brief Přímé porovnání rozsahů bez závislosti na otisku a společné citování CSV pro přehled a dávku.
 */
#include "catalog.hpp"
#include "session.hpp"
#include <libintl.h>
#include <optional>
#include <iomanip>
#include <locale>
#include <map>
#include <stdexcept>
#include <sstream>
#include <string_view>
#include <tuple>

/** @brief Vyhledá překlad jednou vyhodnoceného řetězce. */
#define _(s) gettext(s)
namespace tape {

const char *status_text(TapeStatus status) {
    switch (status) {
        case TAPE_OK: return _("OK");
        case TAPE_SHORT: return _("Truncated");
        case TAPE_TAIL: return _("Trailing bytes");
        case TAPE_INVALID: return _("Invalid block");
        case TAPE_XOR: return _("XOR mismatch");
        case TAPE_END_ADDRESS: return _("Possible end address");
        case TAPE_SIZE: return _("Size mismatch");
        default: return _("Unparsed");
    }
}

const char *match_text(Match match) {
    switch (match) {
        case Match::Exact: return _("Same entry");
        case Match::Program: return _("Same MZF");
        case Match::Body: return _("Same body");
        case Match::Changed: return _("Different");
        case Match::First: return _("First occurrence");
        default: return _("Unpaired");
    }
}

namespace {
/** @brief Vypůjčené rozsahy porovnávané přímo po bajtech, bez vlastnictví dat. */
using Key = std::tuple<int,std::string_view,std::string_view>;

/**
 * @brief Vybere porovnávané rozsahy jedné položky.
 * @param r Dokument se stabilními bajty.
 * @param i Platný fyzický index.
 * @param mode Exact, Program nebo Body.
 * @return Klíč platný do změny dokumentu. Prázdný při nedostupnosti úplného MZF.
 */
std::optional<Key> key(const Revision &r,unsigned i,Match mode) {
    auto &e = r.doc->entries[i];
    if (mode == Match::Exact) {
        std::string_view bytes((const char *)r.bytes.data()+e.offset,e.size);
        std::string_view timing((const char *)e.pulses,sizeof e.pulses);
        return Key{r.doc->format,bytes,timing};
    }
    if (!tape_entry_mzf(&e,nullptr,0) || (mode == Match::Body && !e.body_size)) return {};
    return Key{0,std::string_view((const char *)e.header,mode == Match::Program ? 128 : 0),
               e.body_size ? std::string_view((const char *)e.body,e.body_size) : std::string_view{}};
}

/**
 * @brief Zapíše textové pole bezpečně pro zvolený výstup.
 * @param out Cílový textový proud.
 * @param s Vypůjčený text UTF-8 bez nulových znaků.
 * @param type Citování CSV, JSON nebo jeden řádek textu.
 * @post Přidá pole bez oddělovače. Chybu alokace předává volajícímu.
 */
void field(std::ostream &out,const std::string &s,ReportType type) {
    if (type != ReportType::Text) out << '"';
    if (type == ReportType::Csv && !s.empty()) {
        auto i = s.find_first_not_of(" \t\r\n\v\f");
        if (i != std::string::npos && std::string_view("=+-@").find(s[i]) != std::string_view::npos) out << '\'';
    }
    for (unsigned char c : s) {
        if (c < 32) {
            if (type == ReportType::Json)
                out << "\\u00" << std::setfill('0') << std::hex << std::setw(2) << (unsigned)c << std::dec;
            else out << ' ';
        } else {
            if (type == ReportType::Json && (c == '"' || c == '\\')) out << '\\';
            if (type == ReportType::Csv && c == '"') out << '"';
            out << (char)c;
        }
    }
    if (type != ReportType::Text) out << '"';
}
} // namespace

void csvField(std::ostream &out,const std::string &value) {
    field(out,value,ReportType::Csv);
}

void Collection::add(std::string name,const Revision *input,std::string error,bool jp,const std::atomic<bool> &cancel) {
    const char *formats[]{"RAW","MZF/MZT","ZX TAP","TMZ","TZX","WAV"};
    const unsigned amount=input ? input->doc->count : 0;
    if (std::max(1u,amount)>262144u-rows.size())
        throw std::runtime_error(_("The collection exceeds 262144 rows. Select fewer files."));
    if (cancel) throw std::runtime_error(_("Cancelled."));
    auto digest=[](const Bytes &bytes) {
        auto result=fingerprint(bytes);
        if (result.empty()) throw std::runtime_error(_("Cannot compute the collection fingerprint."));
        return result;
    };
    const unsigned number=(unsigned)files.size();
    files.push_back({std::move(name),input ? formats[input->doc->format] : "","",std::move(error)});
    if (amount && input->doc->format!=TAPE_WAV) files.back().digest=digest(input->bytes);
    if (!amount) {
        Row row;
        row.file=number;
        if (input) row.status=TAPE_OK;
        rows.push_back(std::move(row));
    }
    for (unsigned i=0;i<amount;++i) {
        if (cancel) throw std::runtime_error(_("Cancelled."));
        const auto &e=input->doc->entries[i];
        Row row;
        row.file=number;
        row.index=(int)i;
        row.size=e.size;
        row.status=e.status;
        if (e.header) {
            char title[69]{};
            tape_entry_name(&e,jp,title);
            row.name=title;
        } else if (input->doc->format==TAPE_TMZ || input->doc->format==TAPE_TZX) {
            row.name=_(tape_format_block_name(input->doc->format,e.id));
        }
        if (auto size=tape_entry_mzf(&e,nullptr,0)) {
            Bytes mzf(size);
            tape_entry_mzf(&e,mzf.data(),size);
            row.program=digest(mzf);
            if (e.body_size) row.body=digest(Bytes(e.body,e.body+e.body_size));
        }
        rows.push_back(std::move(row));
    }
}

void Collection::count(const std::atomic<bool> &cancel) {
    std::map<std::string_view,unsigned> programs,bodies;
    for (const auto &row:rows) {
        if (cancel) throw std::runtime_error(_("Cancelled."));
        if (!row.program.empty()) ++programs[row.program];
        if (!row.body.empty()) ++bodies[row.body];
    }
    for (auto &row:rows) {
        if (cancel) throw std::runtime_error(_("Cancelled."));
        if (!row.program.empty()) row.copies=programs.at(row.program);
        if (!row.body.empty()) row.bodies=bodies.at(row.body);
    }
}

Bytes Collection::csv(const std::vector<unsigned> &visible,const std::atomic<bool> &cancel) const {
    std::ostringstream stream;
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.imbue(std::locale::classic());
    stream<<"source,file,format,index,name,bytes,status,mzf_sha256,body_sha256,mzf_count,body_count\r\n";
    for (auto pos:visible) {
        if (cancel) throw std::runtime_error(_("Cancelled."));
        const auto &r=rows.at(pos);
        const auto &file=files.at(r.file);
        stream<<r.file+1<<',';
        field(stream,file.name,ReportType::Csv);
        stream<<','<<file.format<<','<<r.index<<',';
        field(stream,r.name,ReportType::Csv);
        stream<<','<<r.size<<',';
        field(stream,file.error.empty() ? status_text(r.status) : _("Read error"),ReportType::Csv);
        stream<<','<<r.program<<','<<r.body<<','<<r.copies<<','<<r.bodies<<"\r\n";
        if (stream.tellp()>64*1024*1024) throw std::runtime_error(_("Filter the collection to fit the 64 MiB CSV limit."));
    }
    auto data=stream.str();
    return {data.begin(),data.end()};
}

std::vector<Pair> compare(const Revision &left,const Revision *right) {
    std::vector<Pair> rows(left.doc->count);
    std::vector<bool> used(right ? right->doc->count : 0);
    for (unsigned i=0; i<rows.size(); ++i) rows[i].left = (int)i;
    for (auto mode : {Match::Exact,Match::Program,Match::Body}) {
        std::map<Key,std::vector<int>> available;
        if (right) {
            for (unsigned j=right->doc->count; j>0; --j) {
                if (used[j-1]) continue;
                if (auto k = key(*right,j-1,mode)) available[*k].push_back((int)j-1);
            }
        }
        for (auto &row : rows) {
            if (row.right >= 0 && right) continue;
            auto k = key(left,row.left,mode);
            if (!k) continue;
            auto &positions = available[*k];
            if (!right && positions.empty()) positions.push_back(row.left);
            else if (!positions.empty() && row.right < 0) {
                row.right = positions.back();
                row.match = mode;
                if (right) {
                    used[row.right] = true;
                    positions.pop_back();
                }
            }
        }
    }
    unsigned j = 0;
    for (auto &row : rows) if (row.right < 0) {
        if (!right) { row.match = Match::First; continue; }
        while (j < used.size() && used[j]) ++j;
        if (j < used.size()) {
            row.right = (int)j++;
            row.match = Match::Changed;
        }
    }
    for (; j<used.size(); ++j) if (!used[j]) rows.push_back({-1,(int)j,Match::Missing});
    return rows;
}

Bytes exportReport(const TapeDocument &doc,const Bytes &source,const Options &options,const Result &result) {
    if (result.data.empty() || !result.error.empty()) return {};
    const char *formats[]={"raw","mzf","tap","tmz","tzx","wav"};
    const char *containers[]={"wav","flac","aiff","au"};
    if ((unsigned)doc.format>=std::size(formats) || (unsigned)options.container>=std::size(containers)) return {};
    const char *target=nullptr;
    switch (options.target) {
        case Target::Wav: target=containers[(unsigned)options.container]; break;
        case Target::Tmz: target="tmz"; break;
        case Target::Mzt: target="mzt"; break;
        case Target::UniCmt: target="unicmt"; break;
        case Target::Tap: target="tap"; break;
        case Target::Tzx: target="tzx"; break;
        default: return {};
    }
    const auto inputHash=outputFingerprint(source);
    const auto outputHash=outputFingerprint(result.data);
    if (inputHash.empty() || outputHash.empty()) return {};
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s << std::boolalpha << "{\"schema\":\"TapeMZ-Export-1\",\n"
      << "\"source\":{\"format\":\"" << formats[doc.format] << "\",\"sha256\":\"" << inputHash
      << "\",\"bytes\":" << source.size() << ",\"entries\":" << doc.count
      << ",\"rate_hz\":" << doc.rate << ",\"frames\":" << doc.frames
      << ",\"channels\":" << (unsigned)doc.channels << ",\"bits\":" << (unsigned)doc.bits << "},\n"
      << "\"output\":{\"format\":\"" << target << "\",\"sha256\":\"" << outputHash
      << "\",\"bytes\":" << result.data.size() << ",\"rate_hz\":" << result.rate
      << ",\"frames\":" << result.frames << "},\n"
      << "\"options\":{\"single\":" << options.single << ",\"rate_hz\":" << options.rate
      << ",\"pause_ms\":" << options.pause << ",\"profile\":";
    field(s,options.profile,ReportType::Json);
    s << ",\"bd\":" << options.bd << ",\"loader\":" << options.loader
      << ",\"verify_audio\":" << options.verifyAudio << ",\"upgrade\":" << options.upgrade
      << ",\"invert\":" << options.invert << ",\"from\":" << options.from << ",\"to\":" << options.to
      << ",\"channel\":" << options.channel << ",\"machine\":" << options.machine
      << ",\"gap\":" << options.gap << ",\"numerator\":" << options.numerator
      << ",\"denominator\":" << options.denominator << ",\"speed\":" << options.speed
      << ",\"pulses_us\":[" << options.pulses[0] << ',' << options.pulses[1] << ','
      << options.pulses[2] << ',' << options.pulses[3] << "],\"choices\":[";
    bool first=true;
    for (const auto &[index,branch]:options.choices) {
        if (!first) s << ',';
        s << "{\"index\":" << index << ",\"branch\":" << branch << '}';
        first=false;
    }
    s << "]},\n\"route\":[";
    first=true;
    for (auto &step:result.route) {
        if (!first) s << ',';
        s << "{\"index\":" << step.index << ",\"begin\":" << step.begin << ",\"end\":" << step.end
          << ",\"stop\":" << step.stop << '}';
        first=false;
    }
    auto indices=[&](const char *name,const std::vector<unsigned> &values) {
        s << "],\n\"" << name << "\":[";
        for (size_t i=0;i<values.size();++i) s << (i ? "," : "") << values[i];
    };
    indices("block_sources",result.blockSources);
    indices("omitted",result.omitted);
    indices("upgraded",result.upgraded);
    indices("legacy",result.legacy);
    s << "],\n\"verified\":" << result.verified << ",\"verification_error\":";
    field(s,result.verificationError,ReportType::Json);
    s << ",\"warnings\":[";
    for (size_t i=0;i<result.warnings.size();++i) {
        if (i) s << ',';
        field(s,result.warnings[i],ReportType::Json);
    }
    s << "]}\n";
    if (!s) return {};
    auto text=s.str();
    return {text.begin(),text.end()};
}

Bytes catalog(const Revision &r,const Result *analysis,ReportType type,bool jp) {
    std::ostringstream stream;
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.imbue(std::locale::classic());
    const char *formats[]{"RAW","MZF/MZT","ZX TAP","TMZ","TZX","WAV"};
    const char *format = formats[r.doc->format];
    bool json = type == ReportType::Json;
    bool csv = type == ReportType::Csv;
    if (json) stream << "{\"format\":\"" << format << "\",\"bytes\":" << r.bytes.size()
                     << ",\"rate\":" << r.doc->rate << ",\"entries\":[";
    else {
        if (!csv) stream << format << "   " << r.bytes.size() << " B   " << r.doc->rate << " Hz\n";
        stream << (csv ? "kind,index,offset,length,unit,id,name,profile,status,header,body,copy2,start,exec\r\n" :
                        "Kind  Index  Offset  Length  Unit  ID  Name  Profile  Status  Header  Body  Copy2  Start  Exec\n");
    }
    bool first = true;
    auto row = [&](const char *kind,unsigned i,unsigned start,unsigned n,const char *unit,int id,
                   const char *name,const char *profile,const char *status,const char *header,
                   const char *body,bool copy,int load,int exec,const Finding *finding=nullptr) {
        if (json) {
            if (!first) stream << ',';
            first = false;
            stream << "{\"kind\":\"" << kind << "\",\"index\":" << i << ",\"offset\":" << start
                   << ",\"length\":" << n << ",\"unit\":\"" << unit << "\",\"id\":" << id << ",\"name\":";
            field(stream,name,type);
            stream << ",\"profile\":"; field(stream,profile,type);
            stream << ",\"status\":"; field(stream,status,type);
            stream << ",\"header\":"; field(stream,header,type);
            stream << ",\"body\":"; field(stream,body,type);
            stream << ",\"copy2\":" << (copy ? "true" : "false") << ",\"start\":" << load
                   << ",\"exec\":" << exec;
            if (finding) stream << ",\"pass\":" << finding->pass << ",\"channel\":" << finding->channel+1;
            if (!finding) {
                stream << ",\"entry_id\":" << r.entryId(i);
                if (auto slice=r.origin(i); slice.valid()) {
                    stream << ",\"origin\":{\"sha256\":";
                    field(stream,slice.source->digest.c_str(),type);
                    stream << ",\"bytes\":" << slice.source->length << ",\"offset\":" << slice.offset
                           << ",\"length\":" << slice.size << '}';
                }
            }
            TapeIssue issue{};
            if (!finding && tape_document_issue(r.doc.get(),r.bytes.data(),(uint32_t)r.bytes.size(),i,&issue)) {
                // Stabilní klíče pro automatické čtení, vedle lokalizovaného stavu.
                static constexpr const char *codes[]={"ok","short","tail","invalid","xor","size","unparsed","end_address"};
                static constexpr const char *areas[]={"entry","length","header","checksum","address"};
                static_assert(sizeof codes/sizeof *codes==TAPE_END_ADDRESS+1);
                static_assert(sizeof areas/sizeof *areas==TAPE_ISSUE_ADDRESS+1);
                stream << ",\"issue\":{\"code\":\"" << codes[issue.status] << "\",\"area\":\"" << areas[issue.kind]
                       << "\",\"offset\":" << issue.offset << ",\"length\":" << issue.size;
                if (issue.kind==TAPE_ISSUE_HEADER || issue.kind==TAPE_ISSUE_LENGTH)
                    stream << ",\"expected_bytes\":" << issue.expected << ",\"available_bytes\":" << issue.actual;
                if (issue.kind==TAPE_ISSUE_ADDRESS)
                    stream << ",\"end_address\":" << issue.expected << ",\"available_bytes\":" << issue.actual;
                stream << '}';
            }
            stream << '}';
        } else {
            const char *sep = csv ? "," : "  ";
            stream << kind << sep << i << sep << start << sep << n << sep << unit << sep << id;
            for (auto value : {name,profile,status,header,body}) {
                stream << sep;
                field(stream,value,type);
            }
            stream << sep << copy << sep << load << sep << exec << (csv ? "\r\n" : "\n");
        }
    };
    for (unsigned i=0; i<r.doc->count; ++i) {
        auto &e = r.doc->entries[i];
        char name[69];
        tape_entry_name(&e,jp,name);
        auto word = [&](int p) { return e.header ? e.header[p]+256*e.header[p+1] : -1; };
        bool block = r.doc->format == TAPE_TMZ || r.doc->format == TAPE_TZX;
        auto zx=zxName(*r.doc,r.bytes,i);
        row("entry",i,e.offset,e.size,"byte",e.id,e.speed ? "CMTSPEED" : !zx.empty() ? zx.c_str() : !*name && block ? _(tape_format_block_name(r.doc->format,e.id)) : name,
            e.profile,status_text(e.status),"","",false,word(20),word(22));
    }
    if (analysis && analysis->rate) {
        for (unsigned i=0; i<analysis->findings.size(); ++i) {
            auto &f = analysis->findings[i];
            row("record",i,f.begin,f.end-f.begin,"frame",-1,f.name.c_str(),f.format.c_str(),
                f.damaged ? f.recovery.c_str() : f.raw ? _("Raw") : _("Decoded"),
                f.header.c_str(),f.body.c_str(),f.copy2,-1,-1,&f);
        }
    }
    if (json) {
        stream << ']';
        if (analysis && analysis->rate) {
            stream << ",\"coverage\":{\"first\":" << analysis->scanFirst << ",\"last\":" << analysis->scanLast
                   << ",\"retries\":" << analysis->retries << ",\"intervals\":[";
            bool comma=false;
            for (const auto &area:analysis->intervals) {
                if (comma) stream << ',';
                stream << "{\"first\":" << area.first << ",\"last\":" << area.last
                       << ",\"overlap\":" << (area.overlap ? "true" : "false") << '}';
                comma=true;
            }
            stream << "]}";
        }
        stream << "}\n";
    }
    auto s = stream.str();
    return {s.begin(),s.end()};
}
} // namespace tape
