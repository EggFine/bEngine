#include "Core/Log.hpp"

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#ifdef _WIN32
#include <spdlog/sinks/msvc_sink.h>
#endif

namespace be {

std::shared_ptr<spdlog::logger> makeLogger(const std::filesystem::path& file) {
    auto logger = std::make_shared<spdlog::logger>(
        "bEngine", std::make_shared<spdlog::sinks::stderr_color_sink_mt>());
#ifdef _WIN32
    logger->sinks().push_back(std::make_shared<spdlog::sinks::msvc_sink_mt>());
#endif
    if (!file.empty()) {
        try {
            constexpr std::size_t maxSize = 2 * 1024 * 1024;
            logger->sinks().push_back(std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                file.native(), maxSize, 3));
        } catch (const spdlog::spdlog_ex& error) {
            logger->warn("File logging unavailable: {}", error.what());
        }
    }
    logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] [%t] %v");
    logger->flush_on(spdlog::level::info);
    return logger;
}

} // namespace be
