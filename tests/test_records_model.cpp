/**
 * @file test_records_model.cpp
 * @brief Filtr, řazení, výběr a pohyb v seznamu záznamů bez okna.
 */
#include "tapemz/records_model.hpp"
#include <cstdio>

/** @brief Vyhodnotí podmínku právě jednou a při chybě ukončí funkci s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Records model check failed at %d: %s\n",__LINE__,#x); return false; } } while (0)

/** @brief Fyzické indexy řádků. */
using Rows=std::vector<unsigned>;

/** @brief Seznam s pěti viditelnými řádky, vybraný je jen aktivní. @return Model bez řazení. */
static RecordsModel five() {
    RecordsModel m;
    m.rows={0,1,2,3,4};
    return m;
}

/** @brief Ověří výběr myší: prostý klik, Ctrl, Shift a odznačení posledního řádku. @return True při shodě. */
static bool marking() {
    auto m=five();
    CHECK(m.chosen(1)==(Rows{1}) && m.isMarked(1,1) && !m.isMarked(0,1));
    CHECK(m.change(1,3,false,true)==3u && m.marked==(Rows{1,2,3}));
    CHECK(m.change(3,0,true,false)==0u && m.marked==(Rows{0,1,2,3}));
    CHECK(m.change(0,0,true,false)==1u && m.marked==(Rows{1,2,3}));
    CHECK(m.change(1,2,false,false)==2u && m.marked.empty() && !m.unmarked);
    CHECK(!m.change(2,2,true,false) && m.unmarked && m.chosen(2).empty() && !m.isMarked(2,2));
    CHECK(m.change(2,4,true,false)==4u && m.chosen(4)==(Rows{4}));
    m.markAll(4);
    CHECK(m.marked==m.rows && m.anchor==4u);
    m.markNone();
    CHECK(m.unmarked && m.chosen(4).empty() && !m.anchor);
    m.rows={3};
    m.markAll(3);
    CHECK(!m.unmarked && m.marked.empty() && m.chosen(3)==(Rows{3}));
    m.rows.clear();
    m.markAll(3);
    CHECK(m.unmarked);
    return true;
}

/** @brief Ověří, že filtr nechá vybrané jen to, co zůstalo vidět, a nevybere nic navíc. @return True při shodě. */
static bool filtering() {
    auto m=five();
    m.change(1,3,false,true);
    CHECK(m.refilter({0,2,3},3)==3 && m.marked==(Rows{2,3}) && !m.unmarked && !m.anchor);
    CHECK(m.refilter({0,2},3)==2 && m.marked.empty() && m.chosen(2)==(Rows{2}));
    CHECK(m.refilter({0,4},2)==0 && m.unmarked && m.chosen(0).empty());
    CHECK(m.refilter({},0)==0 && m.unmarked && m.rows.empty());
    CHECK(m.refilter({0,1,2},0)==0 && m.unmarked);
    auto n=five();
    n.sortBy(Rows{5,4,3,2,1},false);
    CHECK(n.refilter({1,2},1)==1 && n.sorted.empty() && n.rank.empty() && n.chosen(1)==(Rows{1}));
    return true;
}

/** @brief Ověří stabilní řazení, pozice skrytých řádků a rozsah Shift v pořadí obrazovky. @return True při shodě. */
static bool sorting() {
    RecordsModel m;
    m.rows={0,1,3,4};
    m.sortBy(Rows{7,3,0,7,1},true);
    CHECK(m.sorted==(Rows{0,3,1,4}) && m.position(3)==1 && m.position(2)==4 && m.position(9)==4);
    m.sortBy(Rows{7,3,0,7,1},false);
    CHECK(m.sorted==(Rows{4,1,0,3}));
    m.sortBy(std::vector<std::string>{"b","A","","B","a"},false);
    CHECK(m.sorted==(Rows{1,4,0,3}));
    m.sortBy(std::vector<std::string>{"b","A","","B","a"},true);
    CHECK(m.sorted==(Rows{0,3,1,4}));
    m.markActive();
    CHECK(m.change(4,3,false,true)==3u && m.marked==(Rows{1,3,4}) && m.anchor==4u);
    m.unsort();
    CHECK(m.displayRows()==m.rows && m.position(3)==2 && m.position(2)==4);
    return true;
}

/** @brief Ověří pohyb klávesnicí na okrajích, po stránkách a první stisk bez výběru. @return True při shodě. */
static bool moving() {
    using S=RecordStep;
    auto m=five();
    CHECK(m.target(S::Down,4,2)==4u && m.target(S::Up,0,2)==0u && m.target(S::Down,1,2)==2u);
    CHECK(m.target(S::PageDown,1,2)==3u && m.target(S::PageDown,4,2)==4u && m.target(S::PageUp,1,2)==0u);
    CHECK(m.target(S::First,3,2)==0u && m.target(S::Last,0,2)==4u);
    m.sortBy(Rows{5,4,3,2,1},false);
    CHECK(m.target(S::First,3,2)==4u && m.target(S::Down,3,2)==2u && m.target(S::Last,3,2)==0u);
    m.markNone();
    CHECK(m.target(S::Down,2,2)==2u && m.target(S::Up,2,2)==2u && m.target(S::First,2,2)==4u);
    m.rows.clear();
    m.unsort();
    CHECK(!m.target(S::Down,2,2));
    return true;
}

/** @brief Ověří klíče ze skutečného indexu MZT. @return True při shodě. */
static bool keys() {
    std::vector<uint8_t> data(2*(128+4),0);
    for (unsigned k=0;k<2;++k) {
        auto p=data.data()+k*132;
        p[0]=uint8_t(1+k);
        p[1]=uint8_t('A'+k);
        p[2]=0x0d;
        p[18]=4;
        p[21]=0x12;
        p[22]=uint8_t(k);
    }
    auto doc=tape_document_open(data.data(),uint32_t(data.size()),TAPE_MZF);
    CHECK(doc && doc->count==2);
    const bool same=recordKey(*doc,1,Kind)==2 && recordKey(*doc,0,Length)==132 && recordKey(*doc,0,LoadAddress)==0x1201 &&
        recordKey(*doc,1,RunAddress)==2 && recordKey(*doc,1,Physical)==1 && recordKey(*doc,1,FileOffset)==1;
    tape_document_free(doc);
    CHECK(same);
    return true;
}

/** @brief Spustí kontroly modelu. @return 0 při úspěchu, 1 při neshodě. */
int main() {
    if (!marking() || !filtering() || !sorting() || !moving() || !keys()) return 1;
    std::puts("Records model OK");
    return 0;
}
