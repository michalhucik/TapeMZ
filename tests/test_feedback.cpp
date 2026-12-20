/**
 * @file test_feedback.cpp
 * @brief Fronta chyb a výsledky ve stavovém řádku podle oken, bez vykreslování.
 */
#include "tapemz/feedback.hpp"
#include <cstdio>

/** @brief Vyhodnotí podmínku právě jednou a při chybě ukončí funkci s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Feedback check failed at %d: %s\n",__LINE__,#x); return false; } } while (0)

/** @brief Výsledky patří svému oknu, bez pásky zůstává jen neúspěch. @return True po všech kontrolách. */
static bool lines() {
    Feedback f;
    Tone tone;
    CHECK(f.text(0,true,tone).empty() && tone==Tone::Idle);
    CHECK(f.text(0,false,tone)=="No tape loaded" && tone==Tone::Idle);
    f.ok(0,Operation::Save);
    f.fail(2,Operation::Open,"broken","x.mzt");
    CHECK(f.text(0,true,tone)=="Save - OK" && tone==Tone::Ok);
    CHECK(f.text(0,false,tone)=="No tape loaded" && tone==Tone::Idle);
    CHECK(f.text(2,false,tone)=="Open - FAILED" && tone==Tone::Failed);
    f.note(0,Tone::Ok,"Copied.");
    CHECK(f.text(0,true,tone)=="Copied." && tone==Tone::Ok);
    f.ok(0,Operation::Remove);
    CHECK(f.text(0,true,tone)=="Remove - OK");
    f.clear(0);
    CHECK(f.text(0,true,tone).empty());
    for (int i=0;i<int(Operation::Count);++i) {
        f.ok(0,Operation(i));
        CHECK(f.text(0,true,tone).size()>5);
    }
    return true;
}

/** @brief Chyby se řadí, každá se ohlásí jednou a po zániku okna přejdou na hlavní. @return True po všech kontrolách. */
static bool queue() {
    Feedback f;
    CHECK(!f.waiting() && !f.announce());
    f.fail(3,Operation::Save,"");
    CHECK(!f.waiting());
    f.fail(3,Operation::Save,"first");
    f.fail(0,Operation::Open,"second");
    CHECK(f.waiting() && f.host()==3 && f.announce() && !f.announce());
    f.note(1,Tone::Failed,"text only");
    f.retire(3);
    Tone tone;
    CHECK(f.waiting() && f.host()==0 && f.announce() && !f.announce());
    CHECK(f.text(3,true,tone).empty());
    f.retire(0);
    CHECK(f.waiting() && f.text(0,true,tone)=="Open - FAILED");
    return true;
}

/** @brief Spustí všechny kontroly.
 * @return Nula při úspěchu, jinak 1 s diagnostikou na stderr. */
int main() {
    if (!lines() || !queue()) return 1;
    std::puts("Feedback: status lines and the error queue passed");
    return 0;
}
