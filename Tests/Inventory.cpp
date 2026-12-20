#include "Modules/Inventory/Inventory.hpp"
#include <cstdio>
#include <sstream>
#include <stdexcept>

namespace {
using namespace be::inventory;
void check(bool ok,const char* reason){
    if(!ok)throw std::runtime_error(reason);
}
template<class F> void reject(F run){
    try{run();}catch(const std::invalid_argument&){return;}
    throw std::runtime_error("Invalid item type accepted");
}
}

int main(){
    try{
        Catalog items;
        const int soda=items.add({"soda",4,2});
        const int umbrella=items.add({"umbrella",1,6});
        const int coin=items.add({"coin",99,0});
        reject([&]{items.add({"soda"});});
        reject([&]{items.add({"Bad Id"});});
        reject([&]{items.add({"zero_stack",0});});
        check(items.find("umbrella")==umbrella&&items.find("missing")<0,"Catalog lookup");

        Bag bag(items,12);
        check(bag.add(soda,5)==5&&bag.stacks().size()==2&&bag.load()==10,"Stacks split at the limit");
        check(bag.room(umbrella)==0&&bag.add(umbrella,1)==0,"Capacity blocks heavy items");
        check(bag.add(soda,3)==1&&bag.count(soda)==6&&bag.load()==12,"Partial add fills the remaining room");
        check(bag.add(coin,250)==250&&bag.load()==12,"Weightless items always fit");
        bag.setCapacity(4);
        check(bag.overloaded()&&bag.count(soda)==6&&bag.room(soda)==0,"Lower capacity keeps contents");
        bag.setCapacity(30);
        check(bag.take(0,1)==1&&bag.stacks()[0].count==3,"Take from one stack");
        check(bag.take(99,1)==0&&bag.take(0,0)==0,"Invalid take");
        bag.sort();
        check(bag.stacks().size()==5&&bag.stacks()[0].type==soda&&bag.stacks()[0].count==4&&
              bag.stacks()[1].count==1&&bag.stacks()[2].type==coin,"Sort merges partial stacks in catalog order");

        std::stringstream saved;bag.write(saved);
        Bag copy(items,30);
        check(copy.read(saved)&&copy.load()==bag.load()&&copy.count(coin)==250,"Bag round trip");
        std::istringstream legacy("3 soda 9 lantern 1 coin 5");
        check(copy.read(legacy)&&copy.count(soda)==9&&copy.stacks().size()==4&&copy.count(coin)==5,
              "Unknown ids are skipped and oversized stacks split");
        std::istringstream broken("2 soda 1 umbrella");
        check(!copy.read(broken)&&copy.count(soda)==9,"Malformed bag leaves contents unchanged");

        Ground ground(items);
        ground.place(umbrella,1,{2,0,3});
        ground.place(soda,2,{0,0,0});
        ground.place(soda,1,{.2f,0,.1f});
        ground.place(soda,1,{0,2.5f,0});
        check(ground.piles().size()==3&&ground.piles()[1].count==3,"Nearby piles of one type merge");
        auto near=ground.nearby({0,0,0},2.f,1.6f);
        check(near.size()==1&&near[0]==1,"Reach limits pickups");
        near=ground.nearby({.5f,0,1},4.f,3.f);
        check(near.size()==3&&near[0]==1&&near[2]==0,"Nearest pile first");

        Bag pocket(items,4);
        check(ground.pickUp(1,pocket)==2&&ground.piles()[1].count==1&&pocket.count(soda)==2,"Pickup moves what fits");
        pocket.setCapacity(20);
        check(ground.pickUp(1,pocket)==1&&ground.piles().size()==2,"Empty piles are removed");
        check(ground.drop(pocket,0,2,{5,0,5})==2&&pocket.count(soda)==1&&ground.piles().back().count==2,"Drop");
        check(ground.drop(pocket,9,1,{5,0,5})==0,"Invalid drop");

        std::stringstream world;ground.write(world);
        Ground restored(items);
        check(restored.read(world)&&restored.piles().size()==ground.piles().size()&&
              restored.piles().back().at.x==5.f,"Ground round trip");
        std::istringstream far("1 soda 1 1e9 0 0");
        check(!restored.read(far)&&restored.piles().size()==ground.piles().size(),"Reject positions out of range");
        std::printf("Inventory catalog, capacity, stacking, ground piles and saves passed.\n");
        return 0;
    }catch(const std::exception& e){
        std::fprintf(stderr,"FAIL %s\n",e.what());
        return 1;
    }
}
