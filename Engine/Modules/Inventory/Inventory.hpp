#pragma once
#include <cstddef>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Headless item containers for games. Depends only on C++23. Display names,
// icons and effects stay in the game; the engine only stores ids and counts.
namespace be::inventory {
// Ids are lowercase ASCII words, digits and underscores so saves stay readable.
struct ItemType {
    std::string id;
    int stack=1;  // Most items in one stack.
    int weight=1; // Capacity units per item. Zero-weight items always fit.
};

class Catalog {
public:
    int add(ItemType type); // Returns the index. Throws on an invalid or duplicate type.
    int find(std::string_view id) const; // -1 when unknown.
    const ItemType& operator[](int index) const {return types_.at(size_t(index));}
    int size() const {return int(types_.size());}
private:
    std::vector<ItemType> types_;
    std::unordered_map<std::string,int> index_;
};

struct Stack {int type=-1,count=0;};

// Ordered stacks limited by total weight, such as pockets plus a backpack.
class Bag {
public:
    explicit Bag(const Catalog& catalog,int capacity=0);
    int capacity() const {return capacity_;}
    void setCapacity(int units); // Contents stay when the capacity drops.
    int load() const;
    bool overloaded() const {return load()>capacity_;}
    int room(int type) const; // How many more items of the type fit.
    int add(int type,int count); // Tops up stacks of the type first. Returns the number added.
    int take(size_t stack,int count); // Returns the number removed. Empty stacks are erased.
    int count(int type) const;
    std::span<const Stack> stacks() const {return stacks_;}
    void sort(); // Catalog order. Partial stacks of one type merge.
    void clear() {stacks_.clear();}
    // "<n> <id> <count>...". Reading replaces the contents and ignores capacity.
    // Unknown ids are skipped. Malformed input leaves the bag unchanged.
    void write(std::ostream&) const;
    bool read(std::istream&);
private:
    const Catalog* catalog_;
    int capacity_;
    std::vector<Stack> stacks_;
};

struct Place {float x{},y{},z{};};
struct Pile {int type=-1,count=0;Place at{};};

// Items lying in the world, such as authored pickups and dropped items.
class Ground {
public:
    explicit Ground(const Catalog& catalog):catalog_(&catalog){}
    // Joins a pile of the same type within `merge` metres.
    void place(int type,int count,Place at,float merge=.45f);
    // Piles within `reach` metres horizontally and `height` vertically, nearest first.
    std::vector<size_t> nearby(Place from,float reach,float height) const;
    int pickUp(size_t pile,Bag&); // Moves what fits. Returns the number moved.
    int drop(Bag&,size_t stack,int count,Place at);
    std::span<const Pile> piles() const {return piles_;}
    void clear() {piles_.clear();}
    // "<n> <id> <count> <x> <y> <z>...", with the same rules as Bag.
    void write(std::ostream&) const;
    bool read(std::istream&);
private:
    const Catalog* catalog_;
    std::vector<Pile> piles_;
};
} // namespace be::inventory
