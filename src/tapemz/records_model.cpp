/**
 * @file records_model.cpp
 * @brief Výběr, řazení a pohyb v seznamu záznamů. Kontrakty jsou v hlavičce.
 */
#include "records_model.hpp"
#include <SDL3/SDL_stdinc.h>
#include <algorithm>
#include <iterator>

unsigned recordKey(const TapeDocument &doc,unsigned index,RecordColumn column) {
    const auto &e=doc.entries[index];
    if (column==Kind) return e.header && doc.format==TAPE_MZF ? e.header[0] : e.id;
    if (column==Length) return e.size;
    if (column==LoadAddress || column==RunAddress) {
        const unsigned at=column==LoadAddress ? 20 : 22;
        return e.header && !e.speed ? 1u+e.header[at]+256u*e.header[at+1] : 0u;
    }
    return index;
}

size_t RecordsModel::position(unsigned index) const {
    if (!sorted.empty()) return index<rank.size() ? rank[index] : rows.size();
    const auto it=std::lower_bound(rows.begin(),rows.end(),index);
    return it!=rows.end() && *it==index ? size_t(it-rows.begin()) : rows.size();
}

bool RecordsModel::isMarked(unsigned index,unsigned active) const {
    if (unmarked) return false;
    return marked.empty() ? index==active : std::binary_search(marked.begin(),marked.end(),index);
}

std::vector<unsigned> RecordsModel::chosen(unsigned active) const {
    if (unmarked) return {};
    return marked.empty() ? std::vector<unsigned>{active} : marked;
}

void RecordsModel::markNone() {
    marked.clear();
    anchor.reset();
    unmarked=true;
}

void RecordsModel::markAll(unsigned active) {
    unmarked=rows.empty();
    marked.clear();
    if (rows.size()>1) marked=rows;
    anchor=active;
}

void RecordsModel::markActive() {
    unmarked=false;
    marked.clear();
    anchor.reset();
}

std::optional<unsigned> RecordsModel::change(unsigned active,unsigned index,bool ctrl,bool shift) {
    const auto start=anchor.value_or(active);
    auto group=chosen(active);
    if (shift) {
        auto a=position(start),b=position(index);
        if (a==rows.size()) a=b;
        if (a>b) std::swap(a,b);
        const auto &view=displayRows();
        std::vector<unsigned> range(view.begin()+a,view.begin()+b+1);
        if (!sorted.empty()) std::sort(range.begin(),range.end());
        if (ctrl) {
            std::vector<unsigned> merged;
            std::set_union(group.begin(),group.end(),range.begin(),range.end(),std::back_inserter(merged));
            group.swap(merged);
        } else group.swap(range);
    } else if (ctrl) {
        const auto it=std::lower_bound(group.begin(),group.end(),index);
        if (it==group.end() || *it!=index) group.insert(it,index);
        else if (group.size()==1) {
            markNone();
            anchor=index;
            return {};
        } else {
            group.erase(it);
            index=index==active ? group.front() : active;
        }
    } else group.clear();
    unmarked=false;
    anchor=shift ? start : index;
    marked.clear();
    if (group.size()>1) marked=std::move(group);
    return index;
}

unsigned RecordsModel::refilter(std::vector<unsigned> visible,unsigned active) {
    const auto before=chosen(active);
    std::vector<unsigned> kept;
    std::set_intersection(before.begin(),before.end(),visible.begin(),visible.end(),std::back_inserter(kept));
    rows=std::move(visible);
    unsort();
    const auto shown=[&](unsigned i) { return std::binary_search(rows.begin(),rows.end(),i); };
    if (anchor && !shown(*anchor)) anchor.reset();
    unmarked=kept.empty();
    if (!kept.empty()) {
        if (!std::binary_search(kept.begin(),kept.end(),active)) active=kept.front();
    } else if (!rows.empty() && !shown(active)) active=rows.front();
    marked.clear();
    if (kept.size()>1) marked=std::move(kept);
    return active;
}

void RecordsModel::unsort() {
    sorted.clear();
    rank.clear();
}

void RecordsModel::index(size_t count) {
    rank.assign(count,unsigned(rows.size()));
    for (unsigned j=0;j<sorted.size();++j) rank[sorted[j]]=j;
}

void RecordsModel::sortBy(const std::vector<unsigned> &keys,bool descending) {
    sorted=rows;
    std::stable_sort(sorted.begin(),sorted.end(),[&](unsigned a,unsigned b) {
        return descending ? keys[a]>keys[b] : keys[a]<keys[b];
    });
    index(keys.size());
}

void RecordsModel::sortBy(const std::vector<std::string> &keys,bool descending) {
    sorted=rows;
    std::stable_sort(sorted.begin(),sorted.end(),[&](unsigned a,unsigned b) {
        if (keys[a]==keys[b]) return false;
        const int cmp=SDL_strcasecmp(keys[a].c_str(),keys[b].c_str());
        return descending ? cmp>0 : cmp<0;
    });
    index(keys.size());
}

std::optional<unsigned> RecordsModel::target(RecordStep step,unsigned active,int page) const {
    if (rows.empty()) return {};
    const int last=int(rows.size())-1;
    int at=int(position(active));
    if (unmarked && at<=last && (step==RecordStep::Down || step==RecordStep::Up)) return active;
    switch (step) {
        case RecordStep::Down: ++at; break;
        case RecordStep::Up: --at; break;
        case RecordStep::First: at=0; break;
        case RecordStep::Last: at=last; break;
        case RecordStep::PageDown: at+=page; break;
        case RecordStep::PageUp: at-=page; break;
    }
    return displayRows()[size_t(std::clamp(at,0,last))];
}
