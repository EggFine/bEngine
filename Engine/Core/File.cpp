#include "Core/File.hpp"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace be {
namespace fs = std::filesystem;

namespace {
// Until this returns, a finished file may still be in the system's memory only.
void settle(const fs::path& path) {
    std::FILE* raw = nullptr;
#ifdef _WIN32
    if (_wfopen_s(&raw, path.c_str(), L"r+b")) raw = nullptr;
#else
    raw = std::fopen(path.c_str(), "r+b");
#endif
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(raw, std::fclose);
#ifdef _WIN32
    const bool ok = file && _commit(_fileno(file.get())) == 0;
#else
    const bool ok = file && fsync(fileno(file.get())) == 0;
#endif
    if (!ok) throw std::runtime_error("Cannot flush to disk: " + pathText(path));
}
} // namespace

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

void writeFileReplacing(const fs::path& path, std::string_view bytes, bool durable) {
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
        if (durable) settle(temp);
        fs::rename(temp, path);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        throw;
    }
}
} // namespace be
