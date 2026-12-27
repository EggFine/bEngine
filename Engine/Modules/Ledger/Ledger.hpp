#pragma once

#include "Modules/World/Coord.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What became of a generated world. The seed makes everything in it, so only
// what was changed since is kept: small records, each of one place, that say
// how things are there now. They lie in one file for every 16 by 16 chunks,
// read and written on a thread of their own. The ledger knows nothing of items
// or people. The game numbers its kinds of records and gives their bytes.
// Needs no renderer, window or sound.
namespace be::ledger {

inline constexpr int32_t RegionChunks = 16; // Along each side of a file.

struct RegionPos {
    int32_t x = 0, z = 0;
    static constexpr RegionPos of(world::ChunkPos c) {
        return {int32_t(world::floorDiv(c.x, RegionChunks)), int32_t(world::floorDiv(c.z, RegionChunks))};
    }
    friend constexpr auto operator<=>(const RegionPos&, const RegionPos&) = default;
};

// Where something is: millimetres inside a chunk, X east, Z north, and Y above
// the sea. Whole numbers, so it reads back as it was written on any machine.
struct Point {
    world::ChunkPos chunk;
    int32_t x = 0, y = 0, z = 0; // X and Z in [0, 64000).
    // From metres of the whole world, and back.
    static Point at(double east, double up, double north);
    double east() const { return double(chunk.x) * world::ChunkMetres + x * .001; }
    double up() const { return y * .001; }
    double north() const { return double(chunk.z) * world::ChunkMetres + z * .001; }
    friend constexpr bool operator==(const Point&, const Point&) = default;
};

// What a record is about. Never a pointer, nor a number that depends on what
// was loaded first: the plot a building stands on and which part of it, or the
// corner of a chunk.
struct Key {
    world::WorldPos at; // Decides the file it lies in.
    int32_t kind = 0;   // The game's own number. Saved, so never given to something else.
    int32_t a = 0, b = 0, c = 0; // Which one there, such as storey, room and piece.
    friend constexpr std::strong_ordering operator<=>(const Key& l, const Key& r) {
        if (const auto o = l.at.gx() <=> r.at.gx(); o != 0) return o;
        if (const auto o = l.at.gz() <=> r.at.gz(); o != 0) return o;
        if (const auto o = l.kind <=> r.kind; o != 0) return o;
        if (const auto o = l.a <=> r.a; o != 0) return o;
        if (const auto o = l.b <=> r.b; o != 0) return o;
        return l.c <=> r.c;
    }
    friend constexpr bool operator==(const Key&, const Key&) = default;
};

struct Record {
    int64_t time = 0; // Of the world, when it last changed.
    std::string data; // All there is now, not the difference.
    friend bool operator==(const Record&, const Record&) = default;
};

// What a world was generated from. Records only fit the world they were made
// in, so a save from another version of the generators cannot go on.
struct Origin {
    uint64_t seed = 0;
    uint32_t layout = 0, building = 0; // `GeneratorVersion` of the World and Building modules.
    friend constexpr bool operator==(const Origin&, const Origin&) = default;
};

// Which files a save is made of. The game keeps it, as one line of text, in
// its own save file, the head, beside what it knows of the player. Files are
// never changed once written: a region that changed gets a new one, and the
// head that names it is replaced last. So a save is whole or not there at all,
// and several heads can share the files of one world.
struct Table {
    Origin origin;
    std::string folder; // Name of the world's folder.
    struct Entry {
        RegionPos region;
        uint32_t number = 0; // Of the file. Counts up within the folder.
        friend bool operator==(const Entry&, const Entry&) = default;
    };
    std::vector<Entry> regions; // In order.
    std::string text() const;
    // The line in a head. Nothing when there is none or it is damaged.
    static std::optional<Table> find(std::string_view head);
    friend bool operator==(const Table&, const Table&) = default;
};

// Something the player has to be told.
struct Notice {
    enum class Kind : uint8_t {
        Saved,   // `file` is the head.
        Failed,  // Nothing was replaced, the last save still holds. `file` is what could not be written.
        Damaged, // A region could not be read. It is as generated again, and its file stays where it is.
    };
    Kind kind = Kind::Saved;
    std::filesystem::path file;
    std::string reason;
    RegionPos region;
    uint64_t request = 0; // The save this concerns. Zero for background reads and writes.
};

class Ledger {
public:
    // `worlds` holds one folder for every world. `table` names this one's, and
    // no regions when the world is new. `heads` are all the files that may name
    // files in it: those no head names any more are deleted after a save.
    Ledger(std::filesystem::path worlds, Table table, std::vector<std::filesystem::path> heads);
    ~Ledger(); // Finishes what it is writing. Does not save.
    Ledger(const Ledger&) = delete;
    Ledger& operator=(const Ledger&) = delete;

    // Null when nothing changed there: it is as generated. Good until the next
    // call that is not const. A region that is not in memory yet is read on the
    // spot, so the answer is always right, only slow: ask `ready` first.
    const Record* find(const Key&);
    // Every record of a kind that belongs to a chunk, in order.
    void each(world::ChunkPos, int32_t kind, const std::function<void(const Key&, const Record&)>&);
    void put(const Key&, std::string data, int64_t time);
    void erase(const Key&); // As generated again.

    // Once a frame: reads the regions near a chunk ahead of time and lets go
    // of far ones, which are written first when they changed.
    void follow(world::ChunkPos);
    // Also request a region outside follow()'s radius (e.g. a predicted
    // destination). Duplicate requests coalesce. follow()/finish() collect it.
    void prefetch(world::ChunkPos);
    bool ready(world::ChunkPos) const;

    // Hands everything that changed to the writing thread together with the
    // head. `compose` is called at once, with the table the head must contain.
    // The returned number identifies its Saved or Failed notice, even when
    // it was a region file that failed. If compose throws, no job is queued.
    uint64_t save(const std::filesystem::path& head, const std::function<std::string(const Table&)>& compose);
    bool saving() const;
    void finish(); // Waits until nothing is being written.
    std::vector<Notice> notices(); // Since the last call.

    struct Costs {
        size_t regions = 0, records = 0; // In memory.
        size_t waits = 0;                // Times something was read on the spot.
        double waitWorst = 0;            // Milliseconds.
        size_t written = 0;              // Bytes, by all saves.
        double writeWorst = 0;           // Milliseconds for one save, on the thread.
    };
    Costs costs() const;
    const Origin& origin() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be::ledger
