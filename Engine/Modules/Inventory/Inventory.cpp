#include "Modules/Inventory/Inventory.hpp"
#include <algorithm>
#include <cmath>
#include <istream>
#include <limits>
#include <ostream>
#include <stdexcept>

namespace be::inventory {
namespace {
constexpr int MaxEntries=4096,MaxCount=1'000'000;
bool validId(std::string_view id){
    return !id.empty() && id.size()<=32 && std::ranges::all_of(id,[](char c){
        return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_';
    });
}
bool finite(Place p){
    return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z)&&
           std::abs(p.x)<1e5f&&std::abs(p.y)<1e5f&&std::abs(p.z)<1e5f;
}
}

int Catalog::add(ItemType type){
    if(!validId(type.id)||type.stack<1||type.stack>MaxCount||type.weight<0||type.weight>10'000)
        throw std::invalid_argument("Invalid item type");
    if(index_.contains(type.id))throw std::invalid_argument("Duplicate item id: "+type.id);
    const int n=int(types_.size());
    index_.emplace(type.id,n);
    types_.push_back(std::move(type));
    return n;
}
int Catalog::find(std::string_view id) const {
    const auto it=index_.find(std::string(id));
    return it==index_.end()?-1:it->second;
}

Bag::Bag(const Catalog& catalog,int capacity):catalog_(&catalog),capacity_(std::max(0,capacity)){}
void Bag::setCapacity(int units){capacity_=std::max(0,units);}
int Bag::load() const {
    long long total=0;
    for(const auto& s:stacks_)total+=1LL*s.count*(*catalog_)[s.type].weight;
    return int(std::min<long long>(total,std::numeric_limits<int>::max()));
}
int Bag::room(int type) const {
    if(type<0||type>=catalog_->size())return 0;
    const int weight=(*catalog_)[type].weight;
    if(weight==0)return MaxCount;
    return std::max(0,capacity_-load())/weight;
}
int Bag::add(int type,int count){
    const int added=std::min(std::max(0,count),room(type));
    if(added==0)return 0;
    const int limit=(*catalog_)[type].stack;
    int left=added;
    for(auto& s:stacks_){
        if(s.type!=type||s.count>=limit)continue;
        const int n=std::min(left,limit-s.count);
        s.count+=n;left-=n;
        if(!left)return added;
    }
    for(;left>0;left-=std::min(left,limit))stacks_.push_back({type,std::min(left,limit)});
    return added;
}
int Bag::take(size_t stack,int count){
    if(stack>=stacks_.size()||count<=0)return 0;
    auto& s=stacks_[stack];
    const int n=std::min(count,s.count);
    s.count-=n;
    if(!s.count)stacks_.erase(stacks_.begin()+std::ptrdiff_t(stack));
    return n;
}
int Bag::count(int type) const {
    int n=0;
    for(const auto& s:stacks_)if(s.type==type)n+=s.count;
    return n;
}
void Bag::sort(){
    std::vector<int> totals(size_t(catalog_->size()));
    for(const auto& s:stacks_)totals[size_t(s.type)]+=s.count;
    stacks_.clear();
    for(int type=0;type<catalog_->size();++type)
        for(int left=totals[size_t(type)],limit=(*catalog_)[type].stack;left>0;left-=std::min(left,limit))
            stacks_.push_back({type,std::min(left,limit)});
}
void Bag::write(std::ostream& out) const {
    out<<stacks_.size();
    for(const auto& s:stacks_)out<<' '<<(*catalog_)[s.type].id<<' '<<s.count;
}
bool Bag::read(std::istream& in){
    int entries{};
    if(!(in>>entries)||entries<0||entries>MaxEntries)return false;
    std::vector<Stack> next;
    for(int i=0;i<entries;++i){
        std::string id;int count{};
        if(!(in>>id>>count)||!validId(id)||count<1||count>MaxCount)return false;
        const int type=catalog_->find(id);
        if(type<0)continue; // Removed from the game. Keep the rest of the save.
        // A smaller stack limit in a later version splits the old stack.
        const int limit=(*catalog_)[type].stack;
        for(;count>0;count-=std::min(count,limit))next.push_back({type,std::min(count,limit)});
    }
    stacks_=std::move(next);
    return true;
}

void Ground::place(int type,int count,Place at,float merge){
    if(type<0||type>=catalog_->size()||count<=0||!finite(at))return;
    for(auto& p:piles_){
        if(p.type==type&&std::hypot(p.at.x-at.x,p.at.z-at.z)<=merge&&std::abs(p.at.y-at.y)<=merge){
            p.count=std::min(MaxCount,p.count+count);
            return;
        }
    }
    piles_.push_back({type,std::min(count,MaxCount),at});
}
std::vector<size_t> Ground::nearby(Place from,float reach,float height) const {
    std::vector<std::pair<float,size_t>> found;
    for(size_t i=0;i<piles_.size();++i){
        const auto& p=piles_[i].at;
        const float d=std::hypot(p.x-from.x,p.z-from.z);
        if(d<=reach&&std::abs(p.y-from.y)<=height)found.push_back({d,i});
    }
    std::ranges::sort(found);
    std::vector<size_t> out;
    for(const auto& f:found)out.push_back(f.second);
    return out;
}
int Ground::pickUp(size_t pile,Bag& bag){
    if(pile>=piles_.size())return 0;
    auto& p=piles_[pile];
    const int moved=bag.add(p.type,p.count);
    p.count-=moved;
    if(!p.count)piles_.erase(piles_.begin()+std::ptrdiff_t(pile));
    return moved;
}
int Ground::drop(Bag& bag,size_t stack,int count,Place at){
    if(stack>=bag.stacks().size()||!finite(at))return 0;
    const int type=bag.stacks()[stack].type;
    const int moved=bag.take(stack,count);
    place(type,moved,at);
    return moved;
}
void Ground::write(std::ostream& out) const {
    const auto precision=out.precision(9); // Exact float round trip.
    out<<piles_.size();
    for(const auto& p:piles_)
        out<<' '<<(*catalog_)[p.type].id<<' '<<p.count<<' '<<p.at.x<<' '<<p.at.y<<' '<<p.at.z;
    out.precision(precision);
}
bool Ground::read(std::istream& in){
    int entries{};
    if(!(in>>entries)||entries<0||entries>MaxEntries)return false;
    std::vector<Pile> next;
    for(int i=0;i<entries;++i){
        std::string id;Pile p;
        if(!(in>>id>>p.count>>p.at.x>>p.at.y>>p.at.z)||!validId(id)||p.count<1||p.count>MaxCount||!finite(p.at))
            return false;
        p.type=catalog_->find(id);
        if(p.type>=0)next.push_back(p);
    }
    piles_=std::move(next);
    return true;
}
} // namespace be::inventory
