#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "CanvasPass.hpp"
#include "Renderer/Layer3D.hpp"
#include <SDL3/SDL.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace be {
namespace {
using Microsoft::WRL::ComPtr;
constexpr char shader[] = R"(
cbuffer View : register(b0) {
    column_major float4x4 vp;
    column_major float4x4 model;
    column_major float4x4 normalMatrix;
    float4 tint, eye, sun, light, ambient;
};
struct In {float3 p:POSITION; float3 n:NORMAL; float4 color:COLOR;};
struct V {float4 p:SV_POSITION;float3 shade:COLOR;};
float3 unit(float3 v){return v*rsqrt(max(dot(v,v),1.e-12));}
V vertexMain(In i){
    float4 p=mul(model,float4(i.p,1));
    float3 n=unit(mul(normalMatrix,float4(i.n,0)).xyz);
    float3 view=unit(eye.xyz-p.xyz), l=unit(sun.xyz);
    float rim=1-saturate(dot(n,view)), spec=saturate(dot(n,unit(l+view)));
    V o;
    o.p=mul(vp,p);
    o.shade=(ambient.xyz+light.xyz*max(0,dot(n,l)))*tint.xyz*i.color.xyz+
        sun.w*(pow(spec,40)+.3*rim*rim*rim)*light.xyz;
    return o;
}
float4 pixelMain(V i):SV_TARGET {return float4(sqrt(saturate(i.shade)),1);}
)";
struct Constants {
    glm::mat4 vp, model, normals;
    glm::vec4 tint, eye, sun, light, ambient;
};
static_assert(sizeof(Constants) % 16 == 0);

ComPtr<ID3DBlob> compile(const char* entry, const char* profile) {
    ComPtr<ID3DBlob> blob, errors;
    if (FAILED(D3DCompile(shader, sizeof(shader) - 1, "CanvasPass", nullptr, nullptr, entry, profile,
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &errors))) {
        if (errors) SDL_Log("CanvasPass: %s", static_cast<const char*>(errors->GetBufferPointer()));
        return {};
    }
    return blob;
}
} // namespace

struct CanvasPass::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> commands;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Buffer> constants, positions, indices;
    ComPtr<ID3D11DepthStencilView> depth;
    UINT vertexCapacity{}, indexCapacity{}, width{}, height{};
    bool available{};

    bool allocate(ComPtr<ID3D11Buffer>& buffer, UINT bytes, UINT bind) {
        D3D11_BUFFER_DESC desc{};
        desc.BindFlags = bind;
        desc.ByteWidth = bytes;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        return SUCCEEDED(device->CreateBuffer(&desc, nullptr, buffer.ReleaseAndGetAddressOf()));
    }
    bool init(ID3D11Device* gpu) {
        device = gpu;
        const auto v = compile("vertexMain", "vs_4_0"), p = compile("pixelMain", "ps_4_0");
        if (!v || !p || FAILED(gpu->CreateDeferredContext(0, &commands))) return false;
        if (FAILED(gpu->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs)) ||
            FAILED(gpu->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps)))
            return false;
        const D3D11_INPUT_ELEMENT_DESC inputs[]{{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
                                                 offsetof(Vertex, position), D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
                                                 offsetof(Vertex, normal), D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,
                                                 offsetof(Vertex, color), D3D11_INPUT_PER_VERTEX_DATA, 0}};
        D3D11_RASTERIZER_DESC r{};
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_NONE;
        r.DepthClipEnable = TRUE;
        return SUCCEEDED(gpu->CreateInputLayout(inputs, 3, v->GetBufferPointer(), v->GetBufferSize(), &layout)) &&
               SUCCEEDED(gpu->CreateRasterizerState(&r, &raster)) &&
               allocate(constants, sizeof(Constants), D3D11_BIND_CONSTANT_BUFFER);
    }
    bool prepare(UINT w, UINT h, UINT nv, UINT ni) {
        if (width != w || height != h || !depth) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = w;
            d.Height = h;
            d.MipLevels = 1;
            d.ArraySize = 1;
            d.SampleDesc.Count = 1;
            d.Format = DXGI_FORMAT_D32_FLOAT;
            d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
            ComPtr<ID3D11Texture2D> tex;
            if (FAILED(device->CreateTexture2D(&d, nullptr, &tex)) ||
                FAILED(device->CreateDepthStencilView(tex.Get(), nullptr, depth.ReleaseAndGetAddressOf())))
                return false;
            width = w;
            height = h;
        }
        if (nv > vertexCapacity) {
            if (!allocate(positions, nv, D3D11_BIND_VERTEX_BUFFER)) return false;
            vertexCapacity = nv;
        }
        if (ni > indexCapacity) {
            if (!allocate(indices, ni, D3D11_BIND_INDEX_BUFFER)) return false;
            indexCapacity = ni;
        }
        return true;
    }
    bool upload(ID3D11Buffer* buffer, const void* source, size_t bytes) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(commands->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
        std::memcpy(mapped.pData, source, bytes);
        commands->Unmap(buffer, 0);
        return true;
    }
    bool draw(SDL_Texture* texture, ID3D11Texture2D* target, const Layer3D& view) {
        size_t nv = 0, ni = 0;
        for (const auto& m : view.models) {
            if (!m.mesh || m.mesh->indices.size() % 3 ||
                std::abs(glm::determinant(glm::mat3(m.transform))) < 1.e-12f)
                throw std::invalid_argument("Invalid layer model");
            for (auto index : m.mesh->indices)
                if (index >= m.mesh->vertices.size()) throw std::out_of_range("Invalid layer index");
            nv = std::max(nv, m.mesh->vertices.size());
            ni = std::max(ni, m.mesh->indices.size());
        }
        if (nv > UINT_MAX / sizeof(Vertex) || ni > UINT_MAX / sizeof(uint32_t)) return false;
        if (!prepare(texture->w, texture->h, UINT(nv * sizeof(Vertex)), UINT(ni * sizeof(uint32_t))))
            return false;
        ComPtr<ID3D11RenderTargetView> rt;
        if (FAILED(device->CreateRenderTargetView(target, nullptr, &rt))) return false;
        const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
        commands->RSSetViewports(1, &viewport);
        commands->RSSetState(raster.Get());
        commands->OMSetRenderTargets(1, rt.GetAddressOf(), depth.Get());
        constexpr float clear[4]{};
        commands->ClearRenderTargetView(rt.Get(), clear);
        commands->ClearDepthStencilView(depth.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        commands->IASetInputLayout(layout.Get());
        commands->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        commands->VSSetShader(vs.Get(), nullptr, 0);
        commands->PSSetShader(ps.Get(), nullptr, 0);
        commands->VSSetConstantBuffers(0, 1, constants.GetAddressOf());
        constexpr UINT stride = sizeof(Vertex), zero = 0;
        commands->IASetVertexBuffers(0, 1, positions.GetAddressOf(), &stride, &zero);
        commands->IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R32_UINT, 0);
        for (const auto& m : view.models) {
            const auto& mesh = *m.mesh;
            if (mesh.indices.empty()) continue;
            const Constants c{view.viewProjection,
                              m.transform,
                              glm::mat4(glm::transpose(glm::inverse(glm::mat3(m.transform)))),
                              {m.tint, 1},
                              {view.eye, 1},
                              {view.toLight, view.gloss},
                              {view.light, 1},
                              {view.ambient, 1}};
            if (!upload(constants.Get(), &c, sizeof(c)) ||
                !upload(positions.Get(), mesh.vertices.data(), mesh.vertices.size() * sizeof(Vertex)) ||
                !upload(indices.Get(), mesh.indices.data(), mesh.indices.size() * sizeof(uint32_t)))
                return false;
            commands->DrawIndexed(UINT(mesh.indices.size()), 0, 0);
        }
        ComPtr<ID3D11CommandList> list;
        if (FAILED(commands->FinishCommandList(FALSE, &list))) return false;
        ComPtr<ID3D11DeviceContext> immediate;
        device->GetImmediateContext(&immediate);
        // Restore all state cached by the owning SDL renderer.
        immediate->ExecuteCommandList(list.Get(), TRUE);
        return true;
    }
};

CanvasPass::CanvasPass() = default;
CanvasPass::~CanvasPass() = default;
bool CanvasPass::render(SDL_Renderer* renderer, SDL_Texture* texture, const Layer3D& view) {
    auto* gpu = static_cast<ID3D11Device*>(SDL_GetPointerProperty(
        SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr));
    auto* target = static_cast<ID3D11Texture2D*>(SDL_GetPointerProperty(
        SDL_GetTextureProperties(texture), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
    if (!gpu || !target) return false;
    if (!impl_ || impl_->device.Get() != gpu) {
        impl_ = std::make_unique<Impl>();
        impl_->available = impl_->init(gpu);
    }
    if (!impl_->available || !SDL_FlushRenderer(renderer)) return false;
    if (impl_->draw(texture, target, view)) return true;
    impl_->available = false;
    impl_->commands.Reset();
    return false;
}
} // namespace be
