#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "CanvasPass.hpp"
#include "Renderer/Layer3D.hpp"
#include <SDL3/SDL.h>
#include <d3d11.h>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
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
struct Instance {
    column_major float4x4 model, normalMatrix;
    float4 tint;
};
cbuffer View : register(b0) {
    column_major float4x4 vp, shadowVP;
    float4 eye, sun, light, ambient;
    Instance batch[64];
};
Texture2D<float> depthMap:register(t0);
struct In {float3 p:POSITION;float3 n:NORMAL;float4 color:COLOR;};
struct V {float4 p:SV_POSITION;float3 shade:COLOR0;float3 direct:COLOR1;float3 projected:TEXCOORD0;};
float3 unit(float3 v){return v*rsqrt(max(dot(v,v),1.e-12));}
float4 depthMain(In i,uint id:SV_InstanceID):SV_POSITION {
    return mul(shadowVP,mul(batch[id].model,float4(i.p,1)));
}
V vertexMain(In i,uint id:SV_InstanceID){
    float4 p=mul(batch[id].model,float4(i.p,1));
    float3 n=unit(mul(batch[id].normalMatrix,float4(i.n,0)).xyz);
    float3 view=unit(eye.xyz-p.xyz), l=unit(sun.xyz);
    float rim=1-saturate(dot(n,view)), spec=saturate(dot(n,unit(l+view)));
    V o;
    o.p=mul(vp,p);
    float3 albedo=batch[id].tint.xyz*i.color.xyz;
    o.shade=ambient.xyz*albedo;
    o.direct=light.xyz*(max(0,dot(n,l))*albedo+sun.w*(pow(spec,40)+.3*rim*rim*rim));
    o.projected=mul(shadowVP,p+float4(n*eye.w,0)).xyz;
    return o;
}
float4 pixelMain(V i):SV_TARGET {
    float visibility=1;
    if(eye.w>0 && all(abs(i.projected.xy)<.996) && i.projected.z>0 && i.projected.z<1){
        int2 uv=int2((i.projected.xy*float2(.5,-.5)+.5)*1024);
        [unroll] for(int x=-1;x<=1;x++) [unroll] for(int y=-1;y<=1;y++){
            if(i.projected.z-.00065>depthMap.Load(int3(uv+int2(x,y),0)))visibility-=.093;
        }
    }
    return float4(sqrt(saturate(i.shade+visibility*i.direct)),1);
}
)";
struct Instance {
    glm::mat4 model, normals;
    glm::vec4 tint;
};
struct Constants {
    glm::mat4 vp, shadowVP;
    glm::vec4 eye, sun, light, ambient;
    Instance batch[64];
};
static_assert(sizeof(Instance) == 144 && sizeof(Constants) == 192 + 64 * 144);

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
    ComPtr<ID3D11VertexShader> vs, shadowVS;
    ComPtr<ID3D11DepthStencilView> shadowDSV;
    ComPtr<ID3D11ShaderResourceView> shadowSRV;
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
    bool shadows() {
        if (shadowSRV) return true;
        const auto blob = compile("depthMain", "vs_4_0");
        if (!blob || FAILED(device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                                       &shadowVS)))
            return false;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = d.Height = 1024;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R32_TYPELESS;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_DEPTH_STENCIL;
        D3D11_DEPTH_STENCIL_VIEW_DESC dst{};
        dst.Format = DXGI_FORMAT_D32_FLOAT;
        dst.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC src{};
        src.Format = DXGI_FORMAT_R32_FLOAT;
        src.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        src.Texture2D.MipLevels = 1;
        ComPtr<ID3D11Texture2D> texture;
        return SUCCEEDED(device->CreateTexture2D(&d, nullptr, &texture)) &&
               SUCCEEDED(device->CreateDepthStencilView(texture.Get(), &dst, &shadowDSV)) &&
               SUCCEEDED(device->CreateShaderResourceView(texture.Get(), &src, &shadowSRV));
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
        const Mesh* checked = nullptr;
        for (const auto& m : view.models) {
            if (!m.mesh || m.mesh->indices.size() % 3 ||
                std::abs(glm::determinant(glm::mat3(m.transform))) < 1.e-12f)
                throw std::invalid_argument("Invalid layer model");
            if (checked == m.mesh) continue;
            checked = m.mesh;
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
        commands->RSSetState(raster.Get());
        commands->IASetInputLayout(layout.Get());
        commands->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        commands->VSSetConstantBuffers(0, 1, constants.GetAddressOf());
        commands->PSSetConstantBuffers(0, 1, constants.GetAddressOf());
        constexpr UINT stride = sizeof(Vertex), zero = 0;
        commands->IASetVertexBuffers(0, 1, positions.GetAddressOf(), &stride, &zero);
        commands->IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R32_UINT, 0);
        Constants c{};
        c.vp = view.viewProjection;
        c.shadowVP = glm::mat4(1);
        c.eye = {view.eye, 0};
        c.sun = {view.toLight, view.gloss};
        c.light = {view.light, 1};
        c.ambient = {view.ambient, 1};
        const auto submit = [&] {
            for (size_t first = 0; first < view.models.size();) {
                const auto& mesh = *view.models[first].mesh;
                size_t n = 0;
                do {
                    const auto& m = view.models[first++];
                    c.batch[n++] = {m.transform,
                                    glm::mat4(glm::transpose(glm::inverse(glm::mat3(m.transform)))),
                                    {m.tint, 1}};
                } while (first < view.models.size() && n < 64 && view.models[first].mesh == &mesh);
                if (mesh.indices.empty()) continue;
                if (!upload(constants.Get(), &c, offsetof(Constants, batch) + n * sizeof(Instance)) ||
                    !upload(positions.Get(), mesh.vertices.data(), mesh.vertices.size() * sizeof(Vertex)) ||
                    !upload(indices.Get(), mesh.indices.data(), mesh.indices.size() * sizeof(uint32_t)))
                    return false;
                commands->DrawIndexedInstanced(UINT(mesh.indices.size()), UINT(n), 0, 0, 0);
            }
            return true;
        };
        if (view.shadowRadius > .01f && glm::length(view.toLight) > 1.e-5f) {
            if (!shadows()) return false;
            const auto l = glm::normalize(view.toLight);
            const float r = view.shadowRadius;
            c.eye.w = .0022f * r;
            c.shadowVP = glm::orthoRH_ZO(-r, r, -r, r, .001f, 4 * r) *
                         glm::lookAtRH(view.shadowCenter + 2 * r * l, view.shadowCenter,
                                       std::abs(l.y) > .98f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0));
            const D3D11_VIEWPORT map{0, 0, 1024, 1024, 0, 1};
            commands->RSSetViewports(1, &map);
            commands->OMSetRenderTargets(0, nullptr, shadowDSV.Get());
            commands->ClearDepthStencilView(shadowDSV.Get(), D3D11_CLEAR_DEPTH, 1, 0);
            commands->VSSetShader(shadowVS.Get(), nullptr, 0);
            commands->PSSetShader(nullptr, nullptr, 0);
            if (!submit()) return false;
        }
        const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
        commands->RSSetViewports(1, &viewport);
        commands->OMSetRenderTargets(1, rt.GetAddressOf(), depth.Get());
        constexpr float clear[4]{};
        commands->ClearRenderTargetView(rt.Get(), clear);
        commands->ClearDepthStencilView(depth.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        commands->VSSetShader(vs.Get(), nullptr, 0);
        commands->PSSetShader(ps.Get(), nullptr, 0);
        if (c.eye.w > 0) commands->PSSetShaderResources(0, 1, shadowSRV.GetAddressOf());
        if (!submit()) return false;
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
