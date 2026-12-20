#pragma once

#include "Renderer/Display.hpp"
#include "Renderer/SceneView.hpp"
#include "Scene/Mesh.hpp"
#include "Platform/Window.hpp"
#include <spdlog/logger.h>
#include <atomic>
#include <array>
#include <filesystem>
#include <memory>
#include <string>

namespace be {

struct LodStats {
    std::array<uint32_t,4> draws{};
    uint64_t sourceTriangles{}, submittedTriangles{};
};

struct ValidationLog {
    std::atomic_uint warnings{};
    std::atomic_uint errors{};
};

struct RendererOptions {
    std::filesystem::path shaderDirectory;
    std::filesystem::path atlas;
    std::string gpuName;
    bool validation = false;
    bool rayShadows = false;
    bool probe = false;
    DlssMode upscaling = DlssMode::Native;
    uint32_t multiplier = 1;
    bool vsync = true;
    uint32_t maxSamples = 4;
    float resolutionScale = 1.0f;
    bool allowRayToggle = false;
    bool hdrOutput = false;
    FsrMode fsr=FsrMode::Off;
    bool fsrGeneration=false;
    LatencyMode reflex=LatencyMode::Off;
    bool rayReflections=false;
    std::string applicationName = "bEngine";
    bool reverseDepth=false; // Pair with the same option on perspectiveView.
    bool externalPresentation() const {return multiplier>1 || fsrGeneration || fsr!=FsrMode::Off || reflex!=LatencyMode::Off;}
    bool needsNvidia() const {return multiplier>1 || reflex!=LatencyMode::Off || upscaling!=DlssMode::Native;}
};

// The renderer owns its uploaded copy of the mesh. Window and loggers outlive it.
class Renderer final {
public:
    Renderer(Window&, spdlog::logger&, ValidationLog&, const RendererOptions&, const Mesh&);
    ~Renderer();

    [[nodiscard]] const std::string& gpuName() const;
    [[nodiscard]] bool supportsWireframe() const;
    [[nodiscard]] bool rayShadows() const;
    [[nodiscard]] bool rayReflections() const;
    [[nodiscard]] bool supportsRayQueries() const;
    [[nodiscard]] bool usingDlss() const;
    [[nodiscard]] DisplayOutput displayOutput() const;
    void displayChanged();
    [[nodiscard]] Extent renderSize() const;
    [[nodiscard]] LodStats lodStats() const;
    // Change presentation/scaling without destroying the device or SDK session.
    // The caller supplies the original CPU mesh for optional ray scene construction.
    bool reconfigure(const RendererOptions&, const Mesh&);
    // Call only between frames. Stage a replacement before retiring any GPU resources.
    void reloadShaders(const std::filesystem::path& directory);
    void reloadScene(const Mesh&);
    void reloadAtlas(const std::filesystem::path& image);
    [[nodiscard]] uint64_t presentedFrames() const;
    [[nodiscard]] uint64_t renderedFrames() const;
    [[nodiscard]] bool frameGenerationCandidate() const;
    bool prepareDisplay();
    void beforeDisplayChange();
    void beginInput();
    // Returns false when the presentation surface must be retried.
    bool draw(const SceneView& view, const char* capturePath = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be
