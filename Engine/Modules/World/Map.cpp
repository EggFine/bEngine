// Dumps generated layers for Tools/WorldMaps.py, which draws the PNG maps
// with legends. Usage: bEngineWorldMap <directory> [seed]
#include "Modules/World/World.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
using namespace be::world;

// "BEWM", version, width, height, origin x and z, pixel size (decimetres),
// then heights (int32 centimetres) and regions (uint8, top bit set over
// water), rows south to north.
bool raster(Generator& g, const std::filesystem::path& file, int64_t cx, int64_t cz, int width, int height, int64_t pixel) {
    std::vector<int32_t> heights(size_t(width) * size_t(height));
    std::vector<uint8_t> regions(heights.size());
    const int64_t ox = cx - pixel * width / 2, oz = cz - pixel * height / 2;
    for (int z = 0; z < height; ++z)
        for (int x = 0; x < width; ++x) {
            const Sample s = g.sample(ox + x * pixel, oz + z * pixel);
            heights[size_t(z) * width + x] = s.height;
            regions[size_t(z) * width + x] = uint8_t(uint8_t(s.region) | (s.water ? 0x80 : 0));
        }
    std::ofstream f(file, std::ios::binary);
    const int32_t head[4] = {0x4d574542, int32_t(GeneratorVersion), width, height};
    const int64_t place[3] = {ox, oz, pixel};
    f.write(reinterpret_cast<const char*>(head), sizeof head);
    f.write(reinterpret_cast<const char*>(place), sizeof place);
    f.write(reinterpret_cast<const char*>(heights.data()), std::streamsize(heights.size() * sizeof(int32_t)));
    f.write(reinterpret_cast<const char*>(regions.data()), std::streamsize(regions.size()));
    return bool(f);
}

// One feature per line, positions in decimetres:
// "settlement <kind> <x> <z> <radius>",
// "link <kind> <points> (<x> <z> <flags>)...",
// "river <width> <flow> <mouth> (<x> <z>)x5".
bool features(Generator& g, const std::filesystem::path& file, int64_t cx, int64_t cz, int width, int height, int64_t pixel) {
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
                for (const LinkPoint& p : l->points) f << ' ' << p.gx << ' ' << p.gz << ' ' << int(p.flags);
                f << '\n';
            }
    return bool(f);
}

bool map(Generator& g, const std::filesystem::path& dir, const char* name, int64_t cx, int64_t cz, int size, int64_t pixel) {
    return raster(g, dir / (std::string(name) + ".bin"), cx, cz, size, size, pixel) &&
           features(g, dir / (std::string(name) + ".txt"), cx, cz, size, size, pixel);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "Usage: bEngineWorldMap <directory> [seed]\n");
        return 2;
    }
    const std::filesystem::path dir = argv[1];
    const uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 20261221;
    std::filesystem::create_directories(dir);
    Generator g(seed);
    // 48 km at 40 m a pixel.
    if (!map(g, dir, "overview", 0, 0, 1200, 400)) return 1;
    std::printf("Wrote layers for seed %llu to %s\n", (unsigned long long)seed, dir.string().c_str());
    return 0;
}
