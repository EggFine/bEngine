#pragma once

#include "Core/File.hpp"

namespace be {
std::filesystem::path basePath();
std::filesystem::path prefPath(const char* projectId);
} // namespace be
