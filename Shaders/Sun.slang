#include "Material.slang"
struct ShadowView { float4x4 projection; };
[[vk::push_constant]] ConstantBuffer<ShadowView> pass;

struct ShadowInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(2)]] float4 color : COLOR0;
    [[vk::location(3)]] float2 uv : TEXCOORD0;
    [[vk::location(5)]] float2 uv1 : TEXCOORD1;
};
struct ShadowVertex
{
    float4 position : SV_Position;
    float3 texAlpha : TEXCOORD0;
    nointerpolation uint draw : DRAWINDEX;
};

[shader("vertex")]
ShadowVertex vertexMain(ShadowInput v, uint id : SV_VulkanInstanceID)
{
    useDraw(id);
    ShadowVertex o;
    o.draw = id;
    o.position = mul(pass.projection,float4(placedPosition(v.position),1));
    o.texAlpha = float3(texCoords(float4(v.uv,v.uv1),0),v.color.a);
    return o;
}

[shader("fragment")]
void fragmentMain(ShadowVertex v)
{
    useDraw(v.draw);
    if (material.flags.w == 1 && baseMap.Sample(v.texAlpha.xy).a * material.base.a * v.texAlpha.z < material.emissionCutoff.w)
        discard;
}
