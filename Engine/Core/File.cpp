#include "Core/File.hpp"

#include <cstdint>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace be {
namespace fs = std::filesystem;

fs::path fromUtf8(std::string_view text) {
    return std::u8string(text.begin(), text.end());
}

std::string pathText(const fs::path& path) {
    auto s = path.u8string();
    return {s.begin(), s.end()};
}

std::string readFile(const fs::path& path, size_t maxBytes) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = in.tellg();
    if (size < 0 || uintmax_t(size) > maxBytes || size > (std::numeric_limits<std::streamsize>::max)())
        throw std::runtime_error("Unreadable or oversized file: " + pathText(path));
    std::string result(size_t(size), '\0');
    in.seekg(0);
    if (!in.read(result.data(), std::streamsize(size)))
        throw std::runtime_error("Incomplete read: " + pathText(path));
    return result;
}

void writeFileReplacing(const fs::path& path, std::string_view bytes) {
    if (bytes.size() > uintmax_t((std::numeric_limits<std::streamsize>::max)()))
        throw std::length_error("File is too large to write");
    auto temp = path;
    temp += ".tmp";
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot create temporary file: " + pathText(temp));
    try {
        out.write(bytes.data(), std::streamsize(bytes.size()));
        out.close();
        if (!out) throw std::runtime_error("Incomplete write: " + pathText(temp));
        fs::rename(temp, path);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        throw;
    }
}
} // namespace be
