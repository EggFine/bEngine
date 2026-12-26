#pragma once
#include <cstddef>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Headless item storage for games. Depends only on C++23. Display names,
// icons, equipment rules and effects stay in the game. The engine stores ids,
// counts and nested contents, and moves items between slots.
namespace be::inventory {
// Ids are lowercase ASCII words, digits and underscores so saves stay readable.
struct ItemType {
    std::string id;
    int stack=1; // Most items in one slot.
    int size=1;  // Bulk class. A slot takes items up to its own size limit.
    int slots=0; // Slots the item carries, such as pockets or a backpack. Zero for plain items.
    int holds=1; // Largest size those slots accept.
};

// A stack in one slot. An item with slots keeps its contents wherever it goes:
// in another slot, on the ground or in a save.
struct Item {
    int type=-1,count=0;
    int state=0; // Per-item counter for single items, such as rounds loaded or charge left.
    std::vector<Item> contents; // One entry per slot of the type. Empty slots have count 0.
    bool empty() const {return count<=0;}
    bool holding() const; // True when any slot of the contents is filled.
};

class Catalog {
public:
    int add(ItemType type); // Returns the index. Throws on an invalid or duplicate type.
    int find(std::string_view id) const; // -1 when unknown.
    const ItemType& operator[](int index) const {return types_.at(size_t(index));}
    int size() const {return int(types_.size());}
    Item make(int type,int count=1) const; // Containers get their empty slots. Clamped to the stack.
    // A slot with this size limit can take the item. Items holding others never fit in a slot.
    bool fits(const Item&,int limit) const;
private:
    std::vector<ItemType> types_;
    std::unordered_map<std::string,int> index_;
};

// A run of slots that share one size limit, such as both hands or a backpack.
struct Slots {
    std::span<Item> items;
    int limit=1;
};

// How many of the item the runs could take, topping up stacks first.
int room(const Catalog&,std::span<const Slots>,const Item&);
// Moves as much of the item as fits: first onto stacks of the same type in
// run order, then into empty slots. Returns the number moved. The rest stays in `item`.
int store(const Catalog&,std::span<const Slots>,Item& item);
// Drag and drop between two slots. Merges a stack of the same type, moves into
// an empty slot, or swaps when each item fits the other slot. Returns true on change.
bool move(const Catalog&,Item& from,int fromLimit,Item& to,int toLimit);
int count(std::span<const Slots>,int type);
// Merges partial stacks and orders each run by catalog order, empty slots last.
void sort(const Catalog&,std::span<const Slots>);

// "<id>[@<state>] <count> <slots> <item or ->...". Unknown ids read as empty slots.
// Malformed input returns false and leaves the item unchanged.
void write(const Catalog&,std::ostream&,const Item&);
bool read(const Catalog&,std::istream&,Item&);

struct Place {float x{},y{},z{};};
struct Pile {Item item;Place at{};};

// Items lying in the world, such as authored pickups, dropped items and a
// dropped backpack with everything still inside.
class Ground {
public:
    explicit Ground(const Catalog& catalog):catalog_(&catalog){}
    // Stackable items join a pile of the same type within `merge` metres.
    // Every single item keeps its own counter, even at identical coordinates.
    void place(Item item,Place at,float merge=.45f);
    // Piles within `reach` metres horizontally and `height` vertically, nearest first.
    std::vector<size_t> nearby(Place from,float reach,float height) const;
    int pickUp(size_t pile,std::span<const Slots>); // Moves what fits. Returns the number moved.
    Item take(size_t pile); // Removes the whole pile.
    Item& item(size_t pile) {return piles_.at(pile).item;}
    void erase(size_t pile); // Removes the pile, for example after it was emptied in place.
    std::span<const Pile> piles() const {return piles_;}
    void clear() {piles_.clear();}
    // "<n> (<item> <x> <y> <z>)...", with the same rules as Item.
    void write(std::ostream&) const;
    bool read(std::istream&);
private:
    const Catalog* catalog_;
    std::vector<Pile> piles_;
};
} // namespace be::inventory
