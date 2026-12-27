#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace be::assets {
std::string assetName(const std::string& path);
struct PackedFile { std::string name, bytes; };
// Called in name order. A cooker may change the name and/or contents.
using Cook = std::function<PackedFile(PackedFile)>;
void packDirectory(const std::filesystem::path& root, const std::filesystem::path& output, Cook cook = {});

class Pack {
public:
    explicit Pack(std::filesystem::path);
    std::string read(const std::string& name, size_t limit) const;
    size_t size() const { return index_.size(); }
private:
    std::filesystem::path path_;
    struct Range { uint64_t offset, size; };
    std::map<std::string, Range> index_;
};
} // namespace be::assets
