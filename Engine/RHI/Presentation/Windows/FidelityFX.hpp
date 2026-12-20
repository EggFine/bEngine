#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <filesystem>
#include <memory>
#include <glm/glm.hpp>
#include <cstdint>
#include <stdexcept>

namespace be::presentation {
struct FsrInput {
    glm::vec2 jitter{};
    glm::mat4 inverseView{};
    float dt{},nearPlane{},farPlane{},fov{};
    bool reset{};
};
class FidelityFX {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit FidelityFX(const std::filesystem::path&);
    ~FidelityFX();
    void create(ID3D12Device*,UINT width,UINT height,UINT renderWidth,UINT renderHeight,DXGI_FORMAT,bool hdr,bool upscale,bool generation,bool reverseDepth);
    void swapchain(HWND,IDXGIFactory*,ID3D12CommandQueue*,DXGI_SWAP_CHAIN_DESC1&,IDXGISwapChain4**);
    void upscale(ID3D12GraphicsCommandList*,const FsrInput&,ID3D12Resource*,ID3D12Resource*,ID3D12Resource*,ID3D12Resource*);
    void prepare(ID3D12GraphicsCommandList*,const FsrInput&,ID3D12Resource*,ID3D12Resource*,ID3D12Resource*);
    void pause();
    void drain();
    uint64_t generated() const;
};
}
