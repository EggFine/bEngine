#include "Assets/Pack.hpp"
#include "Core/File.hpp"
#include <algorithm>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace be::assets {
namespace fs = std::filesystem;
namespace {
constexpr std::string_view magic = "BEPACK01";
constexpr size_t maxName = 4096, maxEntries = 1000000;
void number(std::ostream& out, uint64_t n) {
    for (int i = 0; i < 8; ++i) out.put(char(n >> (8 * i)));
}
uint64_t number(std::istream& in) {
    uint64_t n = 0;
    for (int i = 0; i < 8; ++i) {
        int c = in.get();
        if (c < 0) throw std::runtime_error("Truncated asset pack");
        n |= uint64_t(c) << (8 * i);
    }
    return n;
}
} // namespace
std::string assetName(const std::string& path) {
    std::string text = path;
    std::replace(text.begin(), text.end(), '\\', '/');
    const auto p = fromUtf8(text).lexically_normal();
    if (p.empty() || !p.has_filename() || p == "." || *p.begin() == ".." || p.has_root_path() ||
        text.find(':') != text.npos || text.find('\0') != text.npos || text.size() > maxName)
        throw std::invalid_argument("Invalid relative asset path: " + text);
    const auto name = p.generic_u8string();
    return {name.begin(), name.end()};
}

void packDirectory(const fs::path& root, const fs::path& output, Cook cook) {
    const auto destination = fs::weakly_canonical(output);
    auto tmp = destination;
    tmp += ".building";
    std::map<std::string, fs::path> paths;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.is_symlink() || !entry.is_regular_file()) continue;
        if (fs::exists(destination) && fs::equivalent(entry.path(), destination)) continue;
        const auto name = assetName(pathText(entry.path().lexically_relative(root)));
        if (!paths.emplace(name, entry.path()).second) throw std::invalid_argument("Duplicate asset " + name);
    }
    if (paths.size() > maxEntries) throw std::length_error("Too many packed assets");
    if (fs::exists(tmp)) throw std::runtime_error("Asset pack temporary file already exists");
    try {
        std::ofstream out(tmp, std::ios::binary);
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out << magic;
        number(out, paths.size());
        std::map<std::string, bool> written;
        for (const auto& [name, path] : paths) {
            PackedFile file{name, readFile(path, std::numeric_limits<size_t>::max())};
            if (cook) file = cook(std::move(file));
            file.name = assetName(file.name);
            if (!written.emplace(file.name, true).second) throw std::invalid_argument("Duplicate cooked asset " + file.name);
            number(out, file.name.size());
            number(out, file.bytes.size());
            out << file.name << file.bytes;
        }
        out.close();
        fs::rename(tmp, destination);
    } catch (...) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        throw;
    }
}

Pack::Pack(fs::path path) : path_(std::move(path)) {
    std::ifstream in(path_, std::ios::binary);
    const auto length = fs::file_size(path_);
    std::string header(magic.size(), '\0');
    if (!in.read(header.data(), std::streamsize(header.size())) || header != magic) throw std::runtime_error("Invalid asset pack");
    const uint64_t count = number(in);
    if (count > maxEntries) throw std::runtime_error("Invalid asset count");
    for (uint64_t i = 0; i < count; ++i) {
        const auto n = number(in), size = number(in);
        if (!n || n > maxName) throw std::runtime_error("Invalid packed name");
        std::string name(size_t(n), '\0');
        if (!in.read(name.data(), std::streamsize(n)) || assetName(name) != name) throw std::runtime_error("Invalid packed path");
        const auto offset = uint64_t(in.tellg());
        if (offset > length || size > length - offset || !index_.emplace(name, Range{offset, size}).second)
            throw std::runtime_error("Invalid packed range");
        in.seekg(std::streamoff(size), std::ios::cur);
    }
    if (!in || uint64_t(in.tellg()) != length) throw std::runtime_error("Unexpected asset pack length");
}
std::string Pack::read(const std::string& name, size_t limit) const {
    const auto it = index_.find(assetName(name));
    if (it == index_.end()) throw std::runtime_error("Missing packed asset " + name);
    const auto [offset, size] = it->second;
    if (size > limit || size > uint64_t(std::numeric_limits<std::streamsize>::max()))
        throw std::length_error("Oversized asset " + name);
    std::ifstream in(path_, std::ios::binary);
    std::string bytes(size_t(size), '\0');
    if (!in.seekg(std::streamoff(offset)) || !in.read(bytes.data(), std::streamsize(size)))
        throw std::runtime_error("Cannot read packed asset " + name);
    return bytes;
}
} // namespace be::assets
