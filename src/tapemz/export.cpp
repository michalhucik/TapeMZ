/**
 * @file export.cpp
 * @brief Ověřený zápis nového souboru nebo potvrzené změny obrazu.
 */
#include "export.hpp"
#if defined(TAPEMZ_TEST_IO) || defined(TAPEMZ_TEST_PUBLISH)
#include "../../tests/tape/write_probe.hpp"
#endif
#include "libs/tape_ops/session.hpp"
#include <fstream>
#include <cstdio>
#include <filesystem>
#include <algorithm>
#include <cstring>
#include <cerrno>
#include <system_error>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs=std::filesystem;
using Reason=WriteFailure::Reason;

/** @brief Zapíše důvod s popisem chyby knihovny C.
 * @param failure Vypůjčený výstup.
 * @param code Hodnota errno, nula pro neznámou příčinu.
 * @return Vždy false pro přímý návrat z volajícího. */
static bool failed(WriteFailure &failure,int code) {
    failure.reason=Reason::System;
    failure.system=code ? std::generic_category().message(code) : std::string();
    return false;
}

#ifdef _WIN32
/** @brief Zapíše důvod s popisem chyby Win32 v UTF-8.
 * @param failure Vypůjčený výstup.
 * @param code Hodnota GetLastError().
 * @return Vždy false pro přímý návrat z volajícího. */
static bool failedSystem(WriteFailure &failure,DWORD code) {
    failure.reason=Reason::System;
    wchar_t text[512];
    auto length=FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,code,0,text,512,nullptr);
    while (length && (text[length-1]==L'\r' || text[length-1]==L'\n' || text[length-1]==L' ')) --length;
    failure.system=length ? fs::path(std::wstring(text,length)).u8string() : "Windows error "+std::to_string(code);
    return false;
}
#endif

/** @brief Zveřejní hotový pracovní soubor pod novým jménem, existující cíl nikdy nepřepíše.
 * @param target Cílová cesta.
 * @param temp Uzavřený pracovní soubor ve stejném adresáři.
 * @param[out] failure Důvod neúspěchu.
 * @pre Volající při neúspěchu uklidí pracovní soubor.
 * @post Po úspěchu pracovní soubor neexistuje.
 * @return True po zveřejnění. */
static bool publishNew(const fs::path &target,const fs::path &temp,WriteFailure &failure) {
#ifdef _WIN32
    if (MoveFileW(temp.c_str(),target.c_str())) return true;
    const auto code=GetLastError();
    if (code!=ERROR_ALREADY_EXISTS && code!=ERROR_FILE_EXISTS) return failedSystem(failure,code);
#else
    int code=0;
#ifdef TAPEMZ_TEST_PUBLISH
    code=tapePublishFault(target,0);
#endif
    if (!code && link(temp.c_str(),target.c_str())!=0) code=errno;
    if (!code) {
        std::error_code ignored;
        fs::remove(temp,ignored);
        return true;
    }
    if (code!=EEXIST) {
        // Svazek bez pevných odkazů: jméno zabere výhradně založený prázdný soubor, rename() ho nahradí hotovým.
        const int fd=open(target.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0666);
        if (fd<0) code=errno;
        else {
            close(fd);
            if (rename(temp.c_str(),target.c_str())==0) return true;
            code=errno;
            unlink(target.c_str());
            return failed(failure,code);
        }
    }
    if (code!=EEXIST) return failed(failure,code);
#endif
    failure.reason=Reason::Exists;
    return false;
}

/** @brief Ověří původní obraz před nahrazením hotovou kopií.
 * @param target Cílová cesta, platná po dobu volání.
 * @param temp Uzavřený pracovní soubor ve stejném adresáři.
 * @param expected SHA-256 původní verze, prázdný řetězec po potvrzeném přepsání libovolného obsahu.
 * @param cancel Volitelná žádost o přerušení před nahrazením.
 * @param[out] failure Důvod neúspěchu.
 * @pre Volající zajistí stabilní adresář a po návratu uklidí nevyužitou kopii, kromě důvodu Detached.
 * @post Sestavení TAPEMZ_TEST_PUBLISH zavolá sondu po úspěšné kontrole původního obsahu.
 * @return True po úspěšném přejmenování, jinak false včetně chyby čtení či alokace. */
static bool publishRevision(const fs::path &target,const fs::path &temp,const std::string &expected,
                            const std::atomic<bool> *cancel,WriteFailure &failure) {
    auto refuse=[&](Reason reason) { failure.reason=reason; return false; };
    try {
        auto status=fs::symlink_status(target);
        if (!fs::exists(status)) return refuse(Reason::Missing);
        if (!fs::is_regular_file(status) || fs::hard_link_count(target)!=1) return refuse(Reason::Linked);
        if (!expected.empty()) {
            auto size=fs::file_size(target);
            if (!size || size>128u*1024*1024) return refuse(Reason::Changed);
            tape::Bytes old(size);
            std::ifstream in(target,std::ios::binary);
            errno=0;
            if (!in.read(reinterpret_cast<char *>(old.data()),size) || in.peek()!=EOF || in.bad()) return failed(failure,errno);
            in.close();
            if (tape::fingerprint(old)!=expected) return refuse(Reason::Changed);
        }
#ifdef TAPEMZ_TEST_PUBLISH
        tapePublishCheckpoint();
#endif
        if (cancel && cancel->load()) return refuse(Reason::Cancelled);
#ifdef _WIN32
        DWORD code=0;
#ifdef TAPEMZ_TEST_PUBLISH
        code=(DWORD)tapePublishFault(target,0);
#endif
        if (!code && ReplaceFileW(target.c_str(),temp.c_str(),nullptr,0,nullptr,nullptr)) return true;
        if (!code) code=GetLastError();
        failedSystem(failure,code);
        // Po chybě 1176 nebo 1177 originál pod svým jménem není a jediná úplná kopie je pracovní soubor.
        if (GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES || GetLastError()!=ERROR_FILE_NOT_FOUND) return false;
        bool moved=true;
#ifdef TAPEMZ_TEST_PUBLISH
        moved=!tapePublishFault(target,1);
#endif
        if (moved && MoveFileW(temp.c_str(),target.c_str())) return true;
        failure.file=temp.u8string();
        return refuse(Reason::Detached);
#else
        if (access(target.c_str(),W_OK)!=0) return failed(failure,errno);
        fs::permissions(temp,status.permissions() & fs::perms::mask);
        fs::rename(temp,target);
        return true;
#endif
    } catch (const fs::filesystem_error &e) {
        failure.reason=Reason::System;
        failure.system=e.code().message();
        return false;
    } catch (const std::exception &) { return failed(failure,ENOMEM); }
}

/** @brief Sdílený zápis do výhradně založeného souboru.
 * @param path Cesta cíle v UTF-8 ve stabilním adresáři.
 * @param data Neměnný obsah do návratu.
 * @param expected Null pro nový soubor, jinak vypůjčený otisk nahrazované verze. Prázdný otisk znamená
 * potvrzené přepsání: obsah cíle se neporovnává a chybějící cíl se založí.
 * @param cancel Volitelná žádost o zrušení.
 * @param done Volitelný čítač bajtů zápisu a ověření.
 * V sestavení testu s TAPEMZ_TEST_IO po každém úseku volá tapeWriteCheckpoint.
 * Sonda TAPEMZ_TEST_PUBLISH u nového cíle proběhne po uzavření pracovní kopie.
 * @param[out] failure Důvod neúspěchu.
 * @return True po zveřejnění. Při chybě nebo zrušení zkusí uklidit pracovní soubor a vrátí false.
 * Pracovní soubor s jedinou úplnou kopií (Detached) ponechá. */
static bool writeVerified(const std::string &path,const std::vector<uint8_t> &data,const std::string *expected,
                   const std::atomic<bool> *cancel,std::atomic<size_t> *done,WriteFailure &failure) {
    failure={};
    auto cancelled=[&]{ return cancel && cancel->load(); };
    if (done) *done=0;
    if (cancelled()) {
        failure.reason=Reason::Cancelled;
        return false;
    }
    if (path.empty() || data.empty()) return false;
    const auto target = fs::u8path(path);
    auto temp = target;
    temp += ".tapemz-part";
#ifdef _WIN32
    FILE *f = _wfopen(temp.c_str(), L"w+bx");
#else
    FILE *f = std::fopen(temp.c_str(), "w+bx");
#endif
    if (!f) {
        const int code=errno;
        failed(failure,code);
        if (code==EEXIST) {
            failure.reason=Reason::Occupied;
            failure.file=temp.u8string();
        }
        return false;
    }
    errno=0;
    bool ok=true;
    for (size_t pos=0; ok && pos<data.size();) {
        auto n=std::min<size_t>(262144,data.size()-pos);
        ok=!cancelled() && std::fwrite(data.data()+pos,1,n,f)==n;
        pos+=n;
#ifdef TAPEMZ_TEST_IO
        if (ok) tapeWriteCheckpoint(path,f,pos);
#endif
        if (ok && done) *done=pos;
    }
    ok=ok && std::fflush(f)==0;
    // Originál se smí nahradit až obsahem, který přežije i výpadek napájení.
#ifdef _WIN32
    if (ok && expected) ok=_commit(_fileno(f))==0;
#else
    if (ok && expected) ok=fsync(fileno(f))==0;
#endif
    ok=ok && std::fseek(f,0,SEEK_SET)==0;
    uint8_t buffer[32768];
    for (size_t pos = 0; ok && pos < data.size(); pos += sizeof buffer) {
        size_t count = std::min(sizeof buffer, data.size()-pos);
        ok = !cancelled() && std::fread(buffer, 1, count, f) == count && std::memcmp(buffer, data.data()+pos, count) == 0;
        if (ok && done) *done=data.size()+pos+count;
    }
    ok = ok && std::fgetc(f) == EOF && std::feof(f) && !std::ferror(f);
    int code=ok ? 0 : errno;
    if (std::fclose(f) != 0 && ok) {
        code=errno;
        ok = false;
    }
    if (!ok) failed(failure,code);
#ifdef TAPEMZ_TEST_PUBLISH
    if (ok && !expected) tapePublishCheckpoint();
#endif
    if (cancelled()) {
        failure.reason=Reason::Cancelled;
        ok=false;
    }
    if (ok && expected && expected->empty()) {
        std::error_code ec;
        if (fs::symlink_status(target,ec).type()==fs::file_type::not_found) expected=nullptr;
    }
    if (expected) {
        if (ok && publishRevision(target,temp,*expected,cancel,failure)) return true;
        if (failure.reason==Reason::Detached) return false;
    } else if (ok && publishNew(target,temp,failure)) return true;
    std::error_code ignored;
    fs::remove(temp, ignored);
    return false;
}

bool save_new_file(const std::string &path,const std::vector<uint8_t> &data,
                   const std::atomic<bool> *cancel,std::atomic<size_t> *done,WriteFailure *failure) {
    WriteFailure ignored;
    return writeVerified(path,data,nullptr,cancel,done,failure ? *failure : ignored);
}

bool replace_tape_file(const std::string &path,const std::vector<uint8_t> &data,
                       const std::string &expected,const std::atomic<bool> *cancel,std::atomic<size_t> *done,
                       WriteFailure *failure) {
    WriteFailure ignored;
    auto &why=failure ? *failure : ignored;
    why={};
    return !expected.empty() && writeVerified(path,data,&expected,cancel,done,why);
}

bool overwrite_file(const std::string &path,const std::vector<uint8_t> &data,
                    const std::atomic<bool> *cancel,std::atomic<size_t> *done,WriteFailure *failure) {
    WriteFailure ignored;
    const std::string any;
    return writeVerified(path,data,&any,cancel,done,failure ? *failure : ignored);
}
