#include "Modules/Inventory/Inventory.hpp"
#include <algorithm>
#include <cmath>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <utility>

namespace be::inventory {
namespace {
constexpr int MaxEntries=4096,MaxCount=1'000'000,MaxSlots=256,MaxDepth=8;
bool validId(std::string_view id){
    return !id.empty() && id.size()<=32 && std::ranges::all_of(id,[](char c){
        return (c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_';
    });
}
bool finite(Place p){
    return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z)&&
           std::abs(p.x)<1e5f&&std::abs(p.y)<1e5f&&std::abs(p.z)<1e5f;
}
bool valid(const Catalog& c,const Item& item){return !item.empty()&&item.type>=0&&item.type<c.size();}
bool plain(const Catalog& c,const Item& item){return c[item.type].slots==0&&item.contents.empty();}
// Units of the item that can join an existing stack in `slot`.
int topUp(const Catalog& c,const Item& slot,const Item& item){
    if(slot.empty()||slot.type!=item.type||!plain(c,slot)||!plain(c,item))return 0;
    return std::max(0,c[item.type].stack-slot.count);
}
bool readItem(const Catalog& c,std::istream& in,Item& out,int depth){
    std::string id;
    if(depth>MaxDepth||!(in>>id))return false;
    if(id=="-"){out={};return true;}
    int count{},slots{},state{};
    if(const auto at=id.find('@');at!=std::string::npos){
        const auto digits=id.substr(at+1);
        if(digits.empty()||digits.size()>9||!std::ranges::all_of(digits,[](char d){return d>='0'&&d<='9';}))return false;
        state=std::stoi(digits);
        id.resize(at);
    }
    if(!validId(id)||!(in>>count>>slots)||count<1||count>MaxCount||slots<0||slots>MaxSlots)return false;
    std::vector<Item> saved(static_cast<size_t>(slots));
    for(auto& s:saved)if(!readItem(c,in,s,depth+1))return false;
    const int type=c.find(id);
    if(type<0){out={};return true;} // Removed from the game. Keep the rest of the save.
    Item item=c.make(type);
    item.count=count;
    item.state=c[type].stack==1?state:0;
    // A later version may change the slot count. Keep what still fits.
    for(size_t i=0;i<saved.size();++i){
        if(saved[i].empty())continue;
        if(i<item.contents.size()&&item.contents[i].empty()){item.contents[i]=std::move(saved[i]);continue;}
        for(auto& free:item.contents)if(free.empty()){free=std::move(saved[i]);break;}
    }
    out=std::move(item);
    return true;
}
}

bool Item::holding() const {
    return std::ranges::any_of(contents,[](const Item& i){return !i.empty();});
}

int Catalog::add(ItemType type){
    if(!validId(type.id)||type.stack<1||type.stack>MaxCount||type.size<1||type.holds<1||
       type.slots<0||type.slots>MaxSlots||(type.slots>0&&type.stack!=1))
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
Item Catalog::make(int type,int count) const {
    if(type<0||type>=size()||count<1)return {};
    const auto& t=types_[size_t(type)];
    return {type,std::min(count,t.stack),0,std::vector<Item>(static_cast<size_t>(t.slots))};
}
bool Catalog::fits(const Item& item,int limit) const {
    return valid(*this,item)&&(*this)[item.type].size<=limit&&!item.holding();
}

int room(const Catalog& c,std::span<const Slots> runs,const Item& item){
    if(!valid(c,item))return 0;
    long long total=0;
    for(const auto& run:runs){
        if(!c.fits(item,run.limit))continue;
        for(const auto& slot:run.items)
            total+=slot.empty()?c[item.type].stack:topUp(c,slot,item);
    }
    return int(std::min<long long>(total,item.count));
}
int store(const Catalog& c,std::span<const Slots> runs,Item& item){
    if(!valid(c,item))return 0;
    const int before=item.count;
    for(const auto& run:runs){
        if(!c.fits(item,run.limit))continue;
        for(auto& slot:run.items){
            const int n=std::min(item.count,topUp(c,slot,item));
            slot.count+=n;item.count-=n;
            if(item.empty())return before;
        }
    }
    for(const auto& run:runs){
        if(!c.fits(item,run.limit))continue;
        for(auto& slot:run.items){
            if(!slot.empty())continue;
            const int n=std::min(item.count,c[item.type].stack);
            if(n==item.count){slot=std::move(item);item={};return before;}
            slot=c.make(item.type,n);item.count-=n;
        }
    }
    return before-item.count;
}
bool move(const Catalog& c,Item& from,int fromLimit,Item& to,int toLimit){
    if(&from==&to||!valid(c,from))return false;
    const int stack=c[from.type].stack;
    if(to.empty()){
        if(!c.fits(from,toLimit))return false;
        if(from.count<=stack){to=std::move(from);from={};}
        else{to=c.make(from.type,stack);from.count-=stack;}
        return true;
    }
    if(const int n=std::min(from.count,topUp(c,to,from))){
        to.count+=n;from.count-=n;
        if(from.empty())from={};
        return true;
    }
    if(to.type==from.type&&plain(c,from))return false; // Full stack of the same item.
    if(from.count>stack||!c.fits(from,toLimit)||!c.fits(to,fromLimit))return false;
    std::swap(from,to);
    return true;
}
int count(std::span<const Slots> runs,int type){
    int n=0;
    for(const auto& run:runs)for(const auto& slot:run.items)if(!slot.empty()&&slot.type==type)n+=slot.count;
    return n;
}
void sort(const Catalog& c,std::span<const Slots> runs){
    for(const auto& run:runs){
        std::vector<Item> held;
        for(auto& slot:run.items)if(!slot.empty())held.push_back(std::move(slot));
        std::ranges::stable_sort(held,{},&Item::type);
        std::vector<Item> merged;
        for(auto& item:held){
            if(!merged.empty()){
                auto& last=merged.back();
                const int n=std::min(item.count,topUp(c,last,item));
                last.count+=n;item.count-=n;
            }
            if(!item.empty())merged.push_back(std::move(item));
        }
        for(size_t i=0;i<run.items.size();++i)run.items[i]=i<merged.size()?std::move(merged[i]):Item{};
    }
}

void write(const Catalog& c,std::ostream& out,const Item& item){
    if(!valid(c,item)){out<<'-';return;}
    out<<c[item.type].id;
    if(item.state>0&&c[item.type].stack==1)out<<'@'<<item.state;
    out<<' '<<item.count<<' '<<item.contents.size();
    for(const auto& inner:item.contents){out<<' ';write(c,out,inner);}
}
bool read(const Catalog& c,std::istream& in,Item& item){
    Item next;
    if(!readItem(c,in,next,0))return false;
    item=std::move(next);
    return true;
}

void Ground::place(Item item,Place at,float merge){
    if(!valid(*catalog_,item)||!finite(at))return;
    if((*catalog_)[item.type].stack>1&&plain(*catalog_,item)){
        for(auto& p:piles_){
            if(p.item.type==item.type&&plain(*catalog_,p.item)&&std::hypot(p.at.x-at.x,p.at.z-at.z)<=merge&&
               std::abs(p.at.y-at.y)<=merge){
                p.item.count=std::min(MaxCount,p.item.count+item.count);
                return;
            }
        }
    }
    piles_.push_back({std::move(item),at});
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
int Ground::pickUp(size_t pile,std::span<const Slots> runs){
    if(pile>=piles_.size())return 0;
    const int moved=store(*catalog_,runs,piles_[pile].item);
    if(piles_[pile].item.empty())erase(pile);
    return moved;
}
Item Ground::take(size_t pile){
    if(pile>=piles_.size())return {};
    Item item=std::move(piles_[pile].item);
    erase(pile);
    return item;
}
void Ground::erase(size_t pile){
    if(pile<piles_.size())piles_.erase(piles_.begin()+std::ptrdiff_t(pile));
}
void Ground::write(std::ostream& out) const {
    const auto precision=out.precision(9); // Exact float round trip.
    out<<piles_.size();
    for(const auto& p:piles_){
        out<<' ';inventory::write(*catalog_,out,p.item);
        out<<' '<<p.at.x<<' '<<p.at.y<<' '<<p.at.z;
    }
    out.precision(precision);
}
bool Ground::read(std::istream& in){
    int entries{};
    if(!(in>>entries)||entries<0||entries>MaxEntries)return false;
    std::vector<Pile> next;
    for(int i=0;i<entries;++i){
        Pile p;
        if(!inventory::read(*catalog_,in,p.item)||!(in>>p.at.x>>p.at.y>>p.at.z)||!finite(p.at))return false;
        if(!p.item.empty())next.push_back(std::move(p));
    }
    piles_=std::move(next);
    return true;
}
} // namespace be::inventory
