#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace be {
std::filesystem::path fromUtf8(std::string_view text);
std::string pathText(const std::filesystem::path& path);
std::string readFile(const std::filesystem::path& path, size_t maxBytes);
// One writer per destination. Throws on failure, leaving the previous file intact.
void writeFileReplacing(const std::filesystem::path& path, std::string_view bytes);
} // namespace be
