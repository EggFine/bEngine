// Dumps generated layers for Tools/WorldMaps.py, which draws the PNG maps
// with legends. Usage: bEngineWorldMap <directory> [seed [villages | streets]],
// with a number of villages, or "streets", to draw only those.
#include "Modules/World/Streetscape.hpp"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
using namespace be::world;

// "BEWM", version, width, height, origin x and z, pixel size (decimetres),
// then heights (int32 centimetres), regions (uint8, top bit set over water)
// and crops (uint8), rows south to north.
bool raster(Generator& g, const std::filesystem::path& file, int64_t cx, int64_t cz, int width, int height, int64_t pixel) {
    std::vector<int32_t> heights(size_t(width) * size_t(height));
    std::vector<uint8_t> regions(heights.size()), crops(heights.size());
    const int64_t ox = cx - pixel * width / 2, oz = cz - pixel * height / 2;
    for (int z = 0; z < height; ++z)
        for (int x = 0; x < width; ++x) {
            const Sample s = g.surface(ox + x * pixel, oz + z * pixel);
            heights[size_t(z) * width + x] = s.height;
            regions[size_t(z) * width + x] = uint8_t(uint8_t(s.region) | (s.water ? 0x80 : 0));
            // The top bit marks the banks between fields.
            const bool bank = pixel <= 50 && s.region == Region::Farmland && !s.water && g.fieldBank(ox + x * pixel, oz + z * pixel);
            crops[size_t(z) * width + x] = uint8_t(uint8_t(s.crop) | (bank ? 0x80 : 0));
        }
    std::ofstream f(file, std::ios::binary);
    const int32_t head[4] = {0x4d574542, int32_t(GeneratorVersion), width, height};
    const int64_t place[3] = {ox, oz, pixel};
    f.write(reinterpret_cast<const char*>(head), sizeof head);
    f.write(reinterpret_cast<const char*>(place), sizeof place);
    f.write(reinterpret_cast<const char*>(heights.data()), std::streamsize(heights.size() * sizeof(int32_t)));
    f.write(reinterpret_cast<const char*>(regions.data()), std::streamsize(regions.size()));
    f.write(reinterpret_cast<const char*>(crops.data()), std::streamsize(crops.size()));
    return bool(f);
}

// One feature per line, positions in decimetres:
// "settlement <kind> <x> <z> <radius>",
// "link <kind> <points> (<x> <z> <flags>)...",
// "river <width> <flow> <mouth> (<x> <z>)x5",
// "street <kind> <width> <bridge> <ax> <az> <bx> <bz>",
// "block <use> (<x> <z>)x4",
// "plot <use> <building> <frontage> <x> <z> <dirX> <dirZ> <width> <depth>",
// "landmark <kind> <x> <z>",
// "pond (<x> <z>)x4", the ponds of villages; the others are in the raster,
// "court <kind> (<x> <z>)x4",
// and close up, a pixel of half a metre or less:
// "fixture <kind> <lamp> <x> <z> <dirX> <dirZ> <length>",
// "wire <house> <ax> <az> <bx> <bz>",
// "bay <kind> <taken> <x> <z> <dirX> <dirZ> <length> <width>".
// Streets, blocks and plots only when `urban` is set: a 48 km map would hold millions.
bool features(Generator& g, const std::filesystem::path& file, int64_t cx, int64_t cz, int width, int height, int64_t pixel, bool urban) {
    std::ofstream f(file);
    const int64_t x0 = cx - pixel * width / 2, z0 = cz - pixel * height / 2;
    const int64_t x1 = x0 + pixel * width, z1 = z0 + pixel * height;
    for (int64_t z = floorDiv(z0, RegionCell) - 1; z <= floorDiv(z1, RegionCell) + 1; ++z)
        for (int64_t x = floorDiv(x0, RegionCell) - 1; x <= floorDiv(x1, RegionCell) + 1; ++x)
            for (const Settlement& s : g.settlements(x, z))
                f << "settlement " << int(s.kind) << ' ' << s.gx << ' ' << s.gz << ' ' << s.radius << '\n';
    for (const RiverSegment& r : g.rivers(floorDiv(x0, RiverCell), floorDiv(z0, RiverCell), floorDiv(x1, RiverCell), floorDiv(z1, RiverCell)))
    {
        int64_t px[5], pz[5];
        g.riverLine(r, px, pz);
        f << "river " << r.width << ' ' << r.flow << ' ' << int(r.mouth);
        for (int i = 0; i < 5; ++i) f << ' ' << px[i] << ' ' << pz[i];
        f << '\n';
    }
    for (int64_t z = floorDiv(z0, RegionCell) - 1; z <= floorDiv(z1, RegionCell) + 1; ++z)
        for (int64_t x = floorDiv(x0, RegionCell) - 1; x <= floorDiv(x1, RegionCell) + 1; ++x)
            for (const Link* l : g.links(x, z)) {
                f << "link " << int(l->kind) << ' ' << l->points.size();
                for (size_t k = 0; k < l->points.size(); ++k) {
                    // Close up, as it is laid at the junctions.
                    LinkPoint p = l->points[k];
                    if (urban && p.gx > x0 - 1000 && p.gx < x1 + 1000 && p.gz > z0 - 1000 && p.gz < z1 + 1000) p = g.laid(*l, k);
                    f << ' ' << p.gx << ' ' << p.gz << ' ' << int(p.flags);
                }
                f << '\n';
            }
    std::vector<const Superblock*> areas;
    for (int64_t j = floorDiv(z0, SuperblockSize) - 1; j <= floorDiv(z1, SuperblockSize) + 1; ++j)
        for (int64_t i = floorDiv(x0, SuperblockSize) - 1; i <= floorDiv(x1, SuperblockSize) + 1; ++i) areas.push_back(&g.superblock(i, j));
    if (urban) {
        const auto villages = g.villagesNear(x0, z0, x1, z1);
        areas.insert(areas.end(), villages.begin(), villages.end());
    }
    {
        for (const Superblock* area : areas) {
            const Superblock& sb = *area;
            for (const Landmark& l : sb.landmarks) f << "landmark " << int(l.kind) << ' ' << l.gx << ' ' << l.gz << '\n';
            if (!urban) continue;
            for (const Street& s : sb.streets)
                f << "street " << int(s.kind) << ' ' << s.width << ' ' << int(s.bridge) << ' ' << s.ax << ' ' << s.az << ' ' << s.bx << ' ' << s.bz << '\n';
            for (const Block& b : sb.blocks) {
                f << "block " << int(b.use);
                for (int k = 0; k < 4; ++k) f << ' ' << b.x[size_t(k)] << ' ' << b.z[size_t(k)];
                f << '\n';
            }
            for (const Pond& p : sb.ponds) {
                f << "pond";
                for (size_t e = 0; e < 4; ++e) f << ' ' << p.x[e] << ' ' << p.z[e];
                f << '\n';
            }
            for (const Court& c : sb.courts) {
                f << "court " << int(c.kind);
                for (size_t e = 0; e < 4; ++e) f << ' ' << c.x[e] << ' ' << c.z[e];
                f << '\n';
            }
            for (const Plot& p : sb.plots)
                f << "plot " << int(p.use) << ' ' << int(p.building) << ' ' << int(p.frontage) << ' ' << p.gx << ' ' << p.gz << ' ' << p.dirX << ' '
                  << p.dirZ << ' ' << p.width << ' ' << p.depth << '\n';
        }
    }
    if (urban && pixel <= 5) {
        Streetscape scape(g);
        for (int64_t z = floorDiv(z0, ChunkSize); z <= floorDiv(z1, ChunkSize); ++z)
            for (int64_t x = floorDiv(x0, ChunkSize); x <= floorDiv(x1, ChunkSize); ++x) {
                const ChunkPos c{int32_t(x), int32_t(z)};
                for (const Fixture& t : scape.fixtures(c)) f << "fixture " << int(t.kind) << ' ' << int(t.lamp) << ' ' << t.gx << ' ' << t.gz << ' ' << t.dirX << ' ' << t.dirZ << ' ' << t.length << '\n';
                for (const Wire& w : scape.wires(c)) f << "wire " << int(w.next == 0) << ' ' << w.from.gx << ' ' << w.from.gz << ' ' << w.to.gx << ' ' << w.to.gz << '\n';
                for (const Bay& b : scape.bays(c)) f << "bay " << int(b.kind) << ' ' << int(b.taken) << ' ' << b.gx << ' ' << b.gz << ' ' << b.dirX << ' ' << b.dirZ << ' ' << b.length << ' ' << b.width << '\n';
            }
    }
    return bool(f);
}

bool map(Generator& g, const std::filesystem::path& dir, const std::string& name, int64_t cx, int64_t cz, int size, int64_t pixel, bool urban) {
    std::printf("%s\n", name.c_str());
    return raster(g, dir / (name + ".bin"), cx, cz, size, size, pixel) && features(g, dir / (name + ".txt"), cx, cz, size, size, pixel, urban);
}

// Centres of the first cities and towns of each kind, nearest the origin first.
std::vector<const Settlement*> places(Generator& g, Region region, SettlementKind kind, size_t count) {
    std::vector<const Settlement*> out;
    for (int64_t r = 0; r < 40 && out.size() < count; ++r)
        for (int64_t z = -r; z <= r; ++z)
            for (int64_t x = -r; x <= r; ++x) {
                if (std::max(std::abs(x), std::abs(z)) != r) continue;
                for (const Settlement& s : g.settlements(x, z))
                    if (s.kind == kind && (kind == SettlementKind::Village || g.sample(s.gx, s.gz).region == region) && out.size() < count) out.push_back(&s);
            }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "Usage: bEngineWorldMap <directory> [seed [villages | streets]]\n");
        return 2;
    }
    const std::filesystem::path dir = argv[1];
    const uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 20261221;
    std::filesystem::create_directories(dir);
    Generator g(seed);
    const struct { Region region; SettlementKind kind; const char* name; } kinds[] = {
        {Region::NewCity, SettlementKind::City, "new_city"}, {Region::OldCity, SettlementKind::City, "old_city"}, {Region::Town, SettlementKind::Town, "town"}};
    // The middle of each kind of town, 360 m across, with what stands along its streets.
    const bool streets = argc > 3 && std::string(argv[3]) == "streets";
    if (streets || argc <= 3)
        for (const auto& k : kinds)
            for (const Settlement* s : places(g, k.region, k.kind, 1))
                if (!map(g, dir, std::string("street_") + k.name + "_1", s->gx, s->gz, 1200, 3, true)) return 1;
    // Villages 600 m across at half a metre a pixel.
    const size_t wanted = streets ? 1 : argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 2;
    int villages = 0;
    for (const Settlement* s : places(g, Region::Wasteland, SettlementKind::Village, wanted))
        if (!map(g, dir, "plan_village_" + std::to_string(++villages), s->gx, s->gz, 1200, 5, true)) return 1;
    if (argc > 3) return 0;
    // 48 km at 40 m a pixel.
    if (!map(g, dir, "overview", 0, 0, 1200, 400, false)) return 1;
    // Several kilometres at 5 m a pixel, and about a kilometre at 1 m a pixel.
    for (const auto& k : kinds) {
        int n = 0;
        for (const Settlement* s : places(g, k.region, k.kind, 2)) {
            const std::string tag = std::string(k.name) + "_" + std::to_string(++n);
            if (!map(g, dir, "area_" + tag, s->gx, s->gz, 1200, 50, true) || !map(g, dir, "plan_" + tag, s->gx, s->gz, 1200, 10, true)) return 1;
        }
    }
    std::printf("Wrote layers for seed %llu to %s\n", (unsigned long long)seed, dir.string().c_str());
    return 0;
}
