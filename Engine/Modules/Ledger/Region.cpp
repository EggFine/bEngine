#include "Modules/Ledger/Region.hpp"

#include "Core/Deterministic.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace be::ledger {

namespace {

constexpr std::string_view Magic = "BELEDGER";
constexpr uint32_t Format = 1; // Of the file, not of what the game writes in it.
constexpr size_t Tail = sizeof(uint64_t);

template <class T> void add(std::string& out, T value) {
    auto bits = std::make_unsigned_t<T>(value);
    for (size_t k = 0; k < sizeof(T); ++k) out.push_back(char(uint8_t(bits >> (8 * k))));
}
uint64_t word(const char* at, size_t bytes) {
    uint64_t value = 0;
    for (size_t k = 0; k < bytes; ++k) value |= uint64_t(uint8_t(at[k])) << (8 * k);
    return value;
}

class Reader {
public:
    explicit Reader(std::string_view bytes) : rest_(bytes) {}
    std::string_view take(size_t bytes) {
        if (bytes > rest_.size()) throw std::runtime_error("ends too early");
        const std::string_view out = rest_.substr(0, bytes);
        rest_.remove_prefix(bytes);
        return out;
    }
    template <class T> T number() { return T(std::make_unsigned_t<T>(word(take(sizeof(T)).data(), sizeof(T)))); }
    bool done() const { return rest_.empty(); }

private:
    std::string_view rest_;
};

} // namespace

uint64_t digest(std::string_view bytes) {
    uint64_t sum = det::hash(bytes.size());
    size_t k = 0;
    for (; k + 8 <= bytes.size(); k += 8) sum = det::hash(sum ^ word(bytes.data() + k, 8));
    if (k < bytes.size()) sum = det::hash(sum ^ word(bytes.data() + k, bytes.size() - k));
    return sum;
}

std::string encode(const Region& region, const Origin& origin) {
    size_t count = 0, bytes = 64;
    for (const auto& [chunk, page] : region.pages) {
        count += page->size();
        for (const auto& [key, record] : *page) bytes += 40 + record.data.size();
    }
    std::string out;
    out.reserve(bytes);
    out += Magic;
    add(out, Format);
    add(out, origin.seed);
    add(out, origin.layout);
    add(out, origin.building);
    add(out, region.pos.x);
    add(out, region.pos.z);
    add(out, uint32_t(count));
    for (const auto& [chunk, page] : region.pages) {
        for (const auto& [key, record] : *page) {
            add(out, chunk);
            add(out, uint16_t(key.at.x));
            add(out, uint16_t(key.at.z));
            add(out, key.kind);
            add(out, key.a);
            add(out, key.b);
            add(out, key.c);
            add(out, record.time);
            add(out, uint32_t(record.data.size()));
            out += record.data;
        }
    }
    add(out, digest(out));
    return out;
}

bool whole(std::string_view bytes) {
    return bytes.size() > Magic.size() + Tail && bytes.starts_with(Magic) &&
           word(bytes.data() + bytes.size() - Tail, Tail) == digest(bytes.substr(0, bytes.size() - Tail));
}

Region decode(std::string_view bytes, const Origin& origin, RegionPos pos) {
    if (!whole(bytes)) throw std::runtime_error("is damaged or incomplete");
    Reader in(bytes.substr(Magic.size(), bytes.size() - Magic.size() - Tail));
    if (const auto format = in.number<uint32_t>(); format != Format)
        throw std::runtime_error("has format " + std::to_string(format) + ", expected " + std::to_string(Format));
    Origin from;
    from.seed = in.number<uint64_t>();
    from.layout = in.number<uint32_t>();
    from.building = in.number<uint32_t>();
    if (from != origin) throw std::runtime_error("belongs to another world");
    Region region;
    region.pos.x = in.number<int32_t>();
    region.pos.z = in.number<int32_t>();
    if (region.pos != pos) throw std::runtime_error("belongs to another region");
    const auto count = in.number<uint32_t>();
    for (uint32_t k = 0; k < count; ++k) {
        const auto chunk = in.number<uint8_t>();
        Key key;
        key.at.chunk = chunkOf(pos, chunk);
        key.at.x = in.number<uint16_t>();
        key.at.z = in.number<uint16_t>();
        if (key.at.x >= world::ChunkSize || key.at.z >= world::ChunkSize) throw std::runtime_error("names a place outside its chunk");
        key.kind = in.number<int32_t>();
        key.a = in.number<int32_t>();
        key.b = in.number<int32_t>();
        key.c = in.number<int32_t>();
        Record record;
        record.time = in.number<int64_t>();
        record.data = in.take(in.number<uint32_t>());
        auto& page = region.pages[chunk];
        if (!page) page = std::make_shared<Page>();
        // They come in order, so each goes to the end.
        const size_t before = page->size();
        page->emplace_hint(page->end(), key, std::move(record));
        if (page->size() == before) throw std::runtime_error("names something twice");
    }
    if (!in.done()) throw std::runtime_error("goes on after its end");
    return region;
}

Point Point::at(double east, double up, double north) {
    const auto whole = [](double metres) { return std::llround(metres * 1000); };
    constexpr int64_t Side = int64_t(world::ChunkMetres) * 1000;
    const int64_t x = whole(east), z = whole(north);
    return {{int32_t(world::floorDiv(x, Side)), int32_t(world::floorDiv(z, Side))},
            int32_t(world::floorMod(x, Side)), int32_t(whole(up)), int32_t(world::floorMod(z, Side))};
}

namespace {

constexpr std::string_view Mark = "LEDGER ";

bool plainName(std::string_view name) {
    return !name.empty() && name.size() <= 64 && std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

// Words of a line, one after the other.
struct Words {
    std::string_view rest;
    std::string_view next() {
        const size_t end = std::min(rest.find(' '), rest.size());
        const std::string_view word = rest.substr(0, end);
        rest.remove_prefix(std::min(end + 1, rest.size()));
        return word;
    }
    template <class T> bool number(T& out) {
        const std::string_view word = next();
        const auto [end, failed] = std::from_chars(word.data(), word.data() + word.size(), out);
        return failed == std::errc() && end == word.data() + word.size() && !word.empty();
    }
};

} // namespace

std::string Table::text() const {
    if (!plainName(folder)) throw std::invalid_argument("Not the name of a world's folder: " + folder);
    std::string out(Mark);
    out += std::to_string(Format) + ' ' + folder + ' ' + std::to_string(origin.seed) + ' ' + std::to_string(origin.layout) + ' ' +
           std::to_string(origin.building) + ' ' + std::to_string(regions.size());
    for (const Entry& e : regions)
        out += ' ' + std::to_string(e.region.x) + ' ' + std::to_string(e.region.z) + ' ' + std::to_string(e.number);
    return out + ' ' + std::to_string(digest(out)) + '\n';
}

std::optional<Table> Table::find(std::string_view head) {
    size_t at = 0;
    while (at < head.size() && !head.substr(at).starts_with(Mark)) at = std::min(head.find('\n', at), head.size() - 1) + 1;
    if (at >= head.size()) return {};
    const std::string_view line = head.substr(at, std::min(head.find_first_of("\r\n", at), head.size()) - at);
    const size_t last = line.rfind(' ');
    uint64_t sum = 0;
    if (!Words{line.substr(last + 1)}.number(sum) || sum != digest(line.substr(0, last))) return {};
    Words words{line.substr(Mark.size(), last - Mark.size())};
    Table table;
    uint32_t format = 0;
    size_t count = 0;
    if (!words.number(format) || format != Format) return {};
    table.folder = words.next();
    if (!plainName(table.folder) || !words.number(table.origin.seed) || !words.number(table.origin.layout) ||
        !words.number(table.origin.building) || !words.number(count) || count > line.size())
        return {};
    table.regions.resize(count);
    for (Entry& e : table.regions)
        if (!words.number(e.region.x) || !words.number(e.region.z) || !words.number(e.number)) return {};
    if (!words.rest.empty()) return {};
    return table;
}

} // namespace be::ledger
