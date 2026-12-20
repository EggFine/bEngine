#pragma once

#include <filesystem>
#include <memory>
#include <spdlog/logger.h>

namespace be {

// The caller owns the logger. No process-global logger or background thread.
[[nodiscard]] std::shared_ptr<spdlog::logger> makeLogger(const std::filesystem::path& file);

} // namespace be
