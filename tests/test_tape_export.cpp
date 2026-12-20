/**
 * @file test_tape_export.cpp
 * @brief Zkouška ověřeného uložení a ochrany existujícího cíle.
 */
#include "tapemz/export.hpp"
#include "libs/tape_ops/session.hpp"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cerrno>

#ifdef TAPEMZ_TEST_PUBLISH
#include "tape/write_probe.hpp"

/** @brief Vypůjčený příznak pouze po dobu synchronní zkoušky posledního bodu zrušení. */
static std::atomic<bool> *lateCancel=nullptr;

void tapePublishCheckpoint() noexcept {
    if (lateCancel) lateCancel->store(true);
}

/** @brief Počet po sobě jdoucích vynucených selhání zveřejnění, nula sondu vypne. */
static int publishFaults=0;

int tapePublishFault(const std::filesystem::path &target,int attempt) noexcept {
    if (attempt>=publishFaults) return 0;
#ifdef _WIN32
    // Chyba 1176 bez zálohy: původní soubor už neexistuje, náhrada zůstala pod svým jménem.
    std::error_code ignored;
    std::filesystem::remove(target,ignored);
    return 1176;
#else
    (void)target;
    return EPERM;
#endif
}

/** @brief Načte celý soubor.
 * @param path Cesta souboru.
 * @return Obsah, prázdný i pro chybějící soubor. */
static tape::Bytes contents(const std::filesystem::path &path) {
    std::ifstream in(path,std::ios::binary);
    return tape::Bytes(std::istreambuf_iterator<char>(in),{});
}

/** @brief Ověří, že neúspěšné zveřejnění nikdy nepřipraví uživatele o obě kopie.
 * Ve Windows napodobí výměnu přerušenou chybou 1176, jinde svazek bez pevných odkazů.
 * @param dir Prázdný adresář vyhrazený testu.
 * @pre Jediné vlákno, bez další aktivní sondy.
 * @return True při zachovaných datech. Po úspěchu adresář vyprázdní.
 * @throws std::exception Při chybě souborového systému nebo alokace. */
static bool survivePublishFault(const std::filesystem::path &dir) {
    namespace fs=std::filesystem;
    const auto target=dir/"fault.mzf",part=dir/"fault.mzf.tapemz-part";
    const auto path=target.u8string();
    const tape::Bytes old{0x41,0x42},data(70000,0xa5);
#ifdef _WIN32
    if (!save_new_file(path,old)) return false;
    publishFaults=1;
    const bool recovered=replace_tape_file(path,data,tape::fingerprint(old));
    publishFaults=0;
    if (!recovered || contents(target)!=data || fs::exists(part)) return false;
    publishFaults=2;
    WriteFailure failure;
    const bool refused=!replace_tape_file(path,old,tape::fingerprint(data),nullptr,nullptr,&failure) &&
                       failure.reason==WriteFailure::Reason::Detached && failure.file==part.u8string();
    publishFaults=0;
    return refused && !fs::exists(target) && contents(part)==old && fs::remove(part) && fs::is_empty(dir);
#else
    publishFaults=1;
    const bool saved=save_new_file(path,data);
    WriteFailure failure;
    const bool refused=!save_new_file(path,old,nullptr,nullptr,&failure) && failure.reason==WriteFailure::Reason::Exists;
    publishFaults=0;
    return saved && refused && contents(target)==data && !fs::exists(part) && fs::remove(target) && fs::is_empty(dir);
#endif
}

/** @brief Ověří důvody, podle kterých program skládá hlášku o neúspěšném uložení.
 * @param dir Prázdný adresář vyhrazený testu.
 * @pre Jediné vlákno, vypnuté sondy.
 * @return True při správných důvodech a netknutých souborech. Po úspěchu adresář vyprázdní.
 * @throws std::exception Při chybě souborového systému nebo alokace. */
static bool explainFailures(const std::filesystem::path &dir) {
    namespace fs=std::filesystem;
    using Reason=WriteFailure::Reason;
    const auto target=dir/"why.mzf",part=dir/"why.mzf.tapemz-part";
    const auto path=target.u8string();
    const tape::Bytes old{0x41,0x42},data{0x43};
    const auto hash=tape::fingerprint(old);
    WriteFailure failure;
    auto replace=[&](const std::string &expected) { return replace_tape_file(path,data,expected,nullptr,nullptr,&failure); };
    if (replace(hash) || failure.reason!=Reason::Missing) return false;
    if (!save_new_file(path,old,nullptr,nullptr,&failure) || failure.reason!=Reason::None) return false;
    if (save_new_file(path,data,nullptr,nullptr,&failure) || failure.reason!=Reason::Exists) return false;
    if (replace(tape::fingerprint(data)) || failure.reason!=Reason::Changed) return false;
    if (!save_new_file(part.u8string(),old)) return false;
    if (replace(hash) || failure.reason!=Reason::Occupied || failure.file!=part.u8string() || contents(part)!=old) return false;
    fs::remove(part);
    if (save_new_file((dir/"missing"/"a.mzf").u8string(),data,nullptr,nullptr,&failure) ||
        failure.reason!=Reason::System || failure.system.empty()) return false;
    return contents(target)==old && replace(hash) && failure.reason==Reason::None && fs::remove(target) && fs::is_empty(dir);
}

/** @brief Ověří potvrzené přepsání: cizí, prázdný i chybějící cíl, zbylý pracovní soubor, odkaz a zrušení.
 * @param dir Prázdný adresář vyhrazený testu, platný po dobu volání.
 * @return True při shodě obsahu i důvodů. Při úspěchu po sobě uklidí.
 * @throws std::exception Při chybě souborového systému nebo alokace. */
static bool confirmedOverwrite(const std::filesystem::path &dir) {
    namespace fs=std::filesystem;
    using Reason=WriteFailure::Reason;
    const auto target=dir/"over.mzf",part=dir/"over.mzf.tapemz-part",twin=dir/"twin.mzf";
    const auto path=target.u8string();
    const tape::Bytes foreign{0x41,0x42},data{0x43,0x44,0x45};
    WriteFailure failure;
    auto write=[&](const std::atomic<bool> *cancel=nullptr) { return overwrite_file(path,data,cancel,nullptr,&failure); };
    if (!write() || failure.reason!=Reason::None || contents(target)!=data) return false;
    for (const auto &old:{foreign,tape::Bytes{}}) {
        std::ofstream(target,std::ios::binary|std::ios::trunc).write(reinterpret_cast<const char *>(old.data()),(std::streamsize)old.size());
        const std::atomic<bool> stop{true};
        if (write(&stop) || failure.reason!=Reason::Cancelled || contents(target)!=old) return false;
        if (!write() || contents(target)!=data) return false;
    }
    if (!save_new_file(part.u8string(),foreign)) return false;
    if (write() || failure.reason!=Reason::Occupied || contents(part)!=foreign || contents(target)!=data) return false;
    fs::remove(part);
    std::error_code ec;
    fs::create_hard_link(target,twin,ec);
    if (!ec && (write() || failure.reason!=Reason::Linked || !fs::remove(twin))) return false;
    return fs::remove(target) && fs::is_empty(dir);
}

/** @brief Zruší vytvoření i náhradu po kontrole všech bajtů před zveřejněním.
 * @param dir Prázdný adresář vyhrazený testu, platný po dobu volání.
 * @pre Jediné vlákno, bez další aktivní sondy.
 * @return True po odmítnutí obou zápisů s původním obsahem a bez zbylých pracovních souborů.
 * @post Při úspěchu odstraní svůj vstup a deaktivuje sondu.
 * @throws std::exception Při chybě souborového systému nebo alokace. */
static bool cancelBeforePublish(const std::filesystem::path &dir) {
    namespace fs=std::filesystem;
    const auto target=dir/"late.mzf";
    const auto path=target.u8string();
    const tape::Bytes old{0x41,0x42},data(262145,0xa5);
    const auto hash=tape::fingerprint(old);
    std::atomic<bool> cancel{false};
    std::atomic<size_t> done{0};
    lateCancel=&cancel;
    const bool created=save_new_file(path,data,&cancel,&done);
    lateCancel=nullptr;
    if (created || !cancel || done!=2*data.size() || !fs::is_empty(dir) || !save_new_file(path,old)) return false;
    cancel=false;
    done=0;
    lateCancel=&cancel;
    const bool replaced=replace_tape_file(path,data,hash,&cancel,&done);
    lateCancel=nullptr;
    if (replaced || !cancel || done!=2*data.size()) return false;
    std::ifstream in(target,std::ios::binary);
    const tape::Bytes actual(std::istreambuf_iterator<char>(in),{});
    in.close();
    return actual==old && fs::remove(target) && fs::is_empty(dir);
}
#endif

#ifdef TAPEMZ_TEST_IO
#include "tape/write_probe.hpp"
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

/** @brief Přesměrování po prvním úseku, aktivní jen během synchronního testu. */
static bool injectFull=false;
/** @brief Kontrolní zápis do přesměrovaného proudu obdržel ENOSPC. */
static bool fullConfirmed=false;

void tapeWriteCheckpoint(const std::string &,std::FILE *file,std::size_t written) {
    if (!injectFull || written!=262144 || std::fflush(file)!=0) return;
    const int device=::open("/dev/full",O_WRONLY|O_CLOEXEC);
    if (device<0) return;
    const int fd=::fileno(file);
    const bool redirected=::dup2(device,fd)==fd;
    ::close(device);
    if (redirected) fullConfirmed=::write(fd,"!",1)==-1 && errno==ENOSPC;
}

/**
 * @brief Vyvolá skutečnou chybu ENOSPC v průběhu zápisu nové i měněné pásky.
 * @param dir Vypůjčený prázdný adresář přístupný výhradně testu.
 * @pre Jediné vlákno, linuxové zařízení /dev/full přijímá otevření pro zápis.
 * @return True po odmítnutí obou výstupů, ověření původních dat a úklidu.
 * Při chybě false, výjimky souborového systému se šíří.
 * @post Při úspěchu nezůstane pracovní soubor ani cíl.
 */
static bool fullDisk(const std::filesystem::path &dir) {
    namespace fs=std::filesystem;
    const auto target=dir/"full.mzf";
    const auto path=target.u8string();
    const tape::Bytes base{1,2,3},payload(1024*1024,0xab);
    const auto hash=tape::fingerprint(base);
    for (bool replace:{false,true}) {
        if (replace && !save_new_file(path,base)) return false;
        std::atomic<size_t> done{0};
        fullConfirmed=false;
        injectFull=true;
        const bool ok=replace ? replace_tape_file(path,payload,hash,nullptr,&done) :
                                save_new_file(path,payload,nullptr,&done);
        injectFull=false;
        if (ok || !fullConfirmed || done!=262144 || fs::exists(path+".tapemz-part")) return false;
        if (!replace && fs::exists(target)) return false;
    }
    std::ifstream input(target,std::ios::binary);
    const tape::Bytes actual(std::istreambuf_iterator<char>(input),{});
    input.close();
    return actual==base && fs::remove(target) && fs::is_empty(dir);
}
#endif

/**
 * @brief Po signálu rodiče zkusí zveřejnit jeden ze dvou odlišných obrazů.
 * @param action Režim --create nebo --replace. Při náhradě se očekává obsah "base".
 * @param variant Identifikátor procesu A nebo B, určuje opakovaný bajt.
 * @pre Rodič vyhradil pracovní adresář a připojil rouru na standardní vstup.
 * @return Nula po zveřejnění, dva po odmítnutí, jedna při porušení protokolu.
 * @post Připravenost hlásí na stdout. Soubor ponechá rodiči pro kontrolu. Rouru ani cizí soubory neodstraňuje.
 */
static int concurrentWriter(const std::string &action,const std::string &variant) {
    if ((action!="--create" && action!="--replace") || (variant!="A" && variant!="B")) return 1;
    const tape::Bytes bytes(1024*1024,(uint8_t)variant.front());
    const auto hash=tape::fingerprint({'b','a','s','e'});
    if (hash.empty() || std::puts("Ready")<0 || std::fflush(stdout)!=0 || std::getchar()!='!') return 1;
    const bool saved=action=="--create" ? save_new_file("race.mzf",bytes) :
                     replace_tape_file("race.mzf",bytes,hash);
    return saved ? 0 : 2;
}

/**
 * @brief Ověří UTF-8 cestu, bajtovou shodu a odmítnutí kolize, změny cíle i zrušení a ověřenou náhradu.
 * @param argc Počet argumentů včetně názvu testu.
 * @param argv Bez voleb pro běžný test, jinak režim a identifikátor pro concurrentWriter.
 * @pre Pracovní adresář dovoluje založení podadresáře. Na Linuxu se ověřuje i ENOSPC pomocí /dev/full.
 * @return Nula při úspěchu, jedna při chybě. Po úspěchu uklidí vlastní soubory. V režimu podprocesu vrací přímo výsledek concurrentWriter.
 */
int main(int argc,char **argv) {
    if (argc==3) return concurrentWriter(argv[1],argv[2]);
    if (argc!=1) return 1;
    namespace fs = std::filesystem;
    auto dir = fs::path("export-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir)) return 1;
#ifdef TAPEMZ_TEST_PUBLISH
    if (!cancelBeforePublish(dir)) return 1;
    std::puts("Cancellation after verification before create and replace passed");
    if (!survivePublishFault(dir)) {
        std::puts("A failed publication lost data or was not recovered");
        return 1;
    }
    std::puts("Recovery from a failed publication passed");
    if (!confirmedOverwrite(dir)) {
        std::fputs("Confirmed overwrite failed\n",stderr);
        return 1;
    }
    if (!explainFailures(dir)) {
        std::puts("A failed write reported a wrong reason");
        return 1;
    }
    std::puts("Reasons of failed writes passed");
#endif
#ifdef TAPEMZ_TEST_IO
    if (!fullDisk(dir)) return 1;
    std::puts("ENOSPC during create and replace passed");
#else
    std::puts("SKIP: ENOSPC injection requires Linux /dev/full");
#endif
    auto file = dir / fs::u8path("Příliš.mzf");
    const std::vector<uint8_t> data{0,1,2,0x1a,0xff,0x0d,0x0a};
    if (!save_new_file(file.u8string(), data) || save_new_file(file.u8string(), {0})) return 1;
    std::ifstream input(file, std::ios::binary);
    std::vector<uint8_t> copy(std::istreambuf_iterator<char>(input), {});
    input.close();
    auto hash=tape::fingerprint(data);
    auto changed=data;
    changed[1]=7;
    std::atomic<bool> cancel{true};
    if (copy!=data || hash.empty() || replace_tape_file(file.u8string(),changed,hash,&cancel) ||
        replace_tape_file(file.u8string(),changed,"") ||
        !replace_tape_file(file.u8string(),changed,hash) ||
        replace_tape_file(file.u8string(),data,hash)) return 1;
    input.open(file,std::ios::binary);
    copy.assign(std::istreambuf_iterator<char>(input),{});
    input.close();
    if (copy != changed || !fs::remove(file) || !fs::remove(dir)) return 1;
    return 0;
}
