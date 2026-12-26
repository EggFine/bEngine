#include "Modules/Inventory/Inventory.hpp"
#include <array>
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
        const int soda=items.add({"soda",4});
        const int umbrella=items.add({"umbrella",1,2});
        const int coin=items.add({"coin",99});
        const int jacket=items.add({"jacket",1,2,2,1});    // Two pockets for small things.
        const int backpack=items.add({"backpack",1,3,4,2}); // Four slots, takes clothes but not itself.
        reject([&]{items.add({"soda"});});
        reject([&]{items.add({"Bad Id"});});
        reject([&]{items.add({"zero_stack",0});});
        reject([&]{items.add({"stacked_bag",5,1,2});});
        check(items.find("umbrella")==umbrella&&items.find("missing")<0,"Catalog lookup");
        check(items.make(backpack).contents.size()==4&&items.make(soda,9).count==4,"Make sizes slots and clamps stacks");

        std::array<Item,2> hands{};
        Item pack=items.make(backpack);
        std::array<Slots,2> carry{{{pack.contents,2},{hands,3}}};
        Item six=items.make(soda,4);six.count=6; // A pile on the ground can exceed one stack.
        check(room(items,carry,six)==6&&store(items,carry,six)==6&&six.empty(),"Store splits across slots");
        check(pack.contents[0].count==4&&pack.contents[1].count==2&&count(carry,soda)==6,"Stacks fill in run order");
        Item more=items.make(soda,3);
        check(store(items,carry,more)==3&&pack.contents[1].count==4&&pack.contents[2].count==1,"Top up before empty slots");
        Item coins=items.make(coin,50);
        Item brolly=items.make(umbrella);
        check(store(items,carry,coins)==50&&store(items,carry,brolly)==1&&!hands[0].empty(),"Fill the last slots");
        Item second=items.make(umbrella);
        check(store(items,carry,second)==1&&!hands[1].empty(),"Second hand");
        Item extra=items.make(umbrella);
        check(room(items,carry,extra)==0&&store(items,carry,extra)==0&&extra.count==1,"Full storage keeps the rest");

        // Containers carry their contents. A filled one never goes into a slot.
        Item coat=items.make(jacket);
        coat.contents[0]=items.make(coin,5);
        check(coat.holding()&&!items.fits(coat,3),"Filled container does not fit a slot");
        coat.contents[0]={};
        check(items.fits(coat,2)&&!items.fits(coat,1)&&!items.fits(pack,2),"Size limits");

        // Drag and drop: merge, move, swap and refuse.
        std::array<Item,3> grid{items.make(soda,3),items.make(soda,2),items.make(umbrella)};
        check(move(items,grid[1],2,grid[0],2)&&grid[0].count==4&&grid[1].count==1,"Merge onto a stack");
        check(!move(items,grid[1],2,grid[0],2),"Full stack of the same item");
        check(move(items,grid[2],2,grid[1],2)&&grid[1].type==umbrella&&grid[2].type==soda,"Swap");
        std::array<Item,1> pocket{};
        check(!move(items,grid[1],2,pocket[0],1)&&grid[1].type==umbrella,"Too bulky for a pocket");
        check(move(items,grid[2],2,pocket[0],1)&&grid[2].empty(),"Move into an empty slot");
        Item filled=items.make(backpack);filled.contents[3]=items.make(coin,1);
        check(!move(items,filled,99,grid[2],3)&&!filled.contents[3].empty(),"Filled backpack stays put");

        std::array<Item,4> messy{items.make(coin,2),Item{},items.make(soda,1),items.make(coin,3)};
        std::array<Slots,1> run{{{messy,3}}};
        sort(items,run);
        check(messy[0].type==soda&&messy[1].type==coin&&messy[1].count==5&&messy[2].empty(),"Sort merges and orders");

        // Saves keep nested contents and survive removed items.
        Item kit=items.make(backpack);
        kit.contents[0]=items.make(soda,3);
        kit.contents[2]=items.make(jacket);
        kit.contents[2].contents[1]=items.make(coin,7);
        std::stringstream saved;write(items,saved,kit);
        Item copy;
        check(read(items,saved,copy)&&copy.contents[2].contents[1].count==7&&copy.contents[0].count==3,"Nested round trip");
        Item loaded=items.make(umbrella);loaded.state=7;
        std::stringstream counter;write(items,counter,loaded);
        check(counter.str()=="umbrella@7 1 0"&&read(items,counter,copy)&&copy.state==7,"Per-item counter round trip");
        std::istringstream badCounter("umbrella@x 1 0");
        check(!read(items,badCounter,copy)&&copy.state==7,"Reject a malformed counter");
        std::istringstream legacy("backpack 1 4 lantern 1 0 - soda 2 0 -");
        check(read(items,legacy,copy)&&copy.contents[0].empty()&&copy.contents[2].count==2,"Unknown ids read as empty slots");
        std::istringstream broken("backpack 1 4 soda 1 0");
        check(!read(items,broken,copy)&&copy.contents[2].count==2,"Malformed item leaves it unchanged");
        std::istringstream shrunk("jacket 1 3 coin 1 0 - coin 2 0");
        check(read(items,shrunk,copy)&&copy.contents.size()==2&&copy.contents[1].count==2,"Fewer slots keep what fits");

        // Non-stackable items at the same point keep their own counters.
        for(const bool reload:{false,true}){
            Ground dropped(items);
            for(int state:{3,10}){
                Item unit=items.make(umbrella);
                unit.state=state;
                dropped.place(std::move(unit),{0,0,0});
            }
            if(reload){
                std::stringstream text;
                dropped.write(text);
                dropped.clear();
                check(dropped.read(text),"Read single items");
            }
            std::array<Item,2> free{};
            std::array<Slots,1> available{{{free,2}}};
            check(dropped.piles().size()==2&&dropped.pickUp(0,available)==1&&dropped.pickUp(0,available)==1&&
                  free[0].state==3&&free[1].state==10&&dropped.piles().empty(),"Lost per-item state in a pile");
        }

        // A dropped backpack keeps everything inside and never merges.
        Ground ground(items);
        ground.place(items.make(umbrella),{2,0,3});
        ground.place(items.make(soda,2),{0,0,0});
        ground.place(items.make(soda,1),{.2f,0,.1f});
        ground.place(items.make(soda,1),{0,2.5f,0});
        ground.place(kit,{.1f,0,0});
        ground.place(items.make(backpack),{.1f,0,0});
        check(ground.piles().size()==5&&ground.piles()[1].item.count==3,"Plain piles merge, containers do not");
        auto near=ground.nearby({0,0,0},2.f,1.6f);
        check(near.size()==3&&near[0]==1,"Reach limits pickups");
        Item lifted=ground.take(3);
        check(lifted.type==backpack&&lifted.contents[2].contents[1].count==7&&ground.piles().size()==4,"Take a whole pile");

        std::array<Item,1> one{};
        std::array<Slots,1> small{{{one,1}}};
        check(ground.pickUp(1,small)==3&&one[0].count==3&&ground.piles().size()==3,"Pickup and remove the pile");
        check(ground.pickUp(0,small)==0&&ground.piles().size()==3,"Pickup refuses bulky items");

        ground.place(std::move(lifted),{5,0,5});
        std::stringstream world;ground.write(world);
        Ground restored(items);
        check(restored.read(world)&&restored.piles().size()==ground.piles().size()&&
              restored.piles().back().item.contents[2].contents[1].count==7&&restored.piles().back().at.x==5.f,
              "Ground round trip with contents");
        std::istringstream far("1 soda 1 0 1e9 0 0");
        check(!restored.read(far)&&restored.piles().size()==ground.piles().size(),"Reject positions out of range");
        std::printf("Inventory catalog, slots, containers, drag and drop, ground piles and saves passed.\n");
        return 0;
    }catch(const std::exception& e){
        std::fprintf(stderr,"FAIL %s\n",e.what());
        return 1;
    }
}
