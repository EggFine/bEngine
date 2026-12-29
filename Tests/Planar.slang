// Optional test capture shader. Select with BENGINE_SHADER_Mirror to
// exercise both atlas layers without any project-specific water assets.
#include "Material.slang"

struct MirrorView
{
    float4x4 projection;
    float4 surface;
    float4 eyeTime;
    float4 plane;
};
[[vk::push_constant]] ConstantBuffer<MirrorView> pass;

struct Input
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float4 color : COLOR0;
    [[vk::location(3)]] float2 uv : TEXCOORD0;
    [[vk::location(5)]] float2 uv1 : TEXCOORD1;
};
struct Output
{
    float4 clip : SV_Position;
    float4 color : COLOR0;
    float3 texHeight : TEXCOORD0;
    nointerpolation uint draw : DRAWINDEX;
};

[shader("vertex")]
Output vertexMain(Input v,uint id : SV_VulkanInstanceID)
{
    useDraw(id);
    float3 p=placedPosition(v.position);
    Output o;
    o.clip=mul(pass.projection,float4(p,1));
    o.texHeight=float3(texCoords(float4(v.uv,v.uv1),0),p.y-pass.plane.x);
    o.color=float4(v.color.rgb*(.45+.55*abs(v.normal.y)),v.color.a);
    o.draw=id;
    return o;
}

[shader("fragment")]
float4 fragmentMain(Output i) : SV_Target
{
    useDraw(i.draw);
    float4 color=baseMap.Sample(i.texHeight.xy)*material.base*i.color;
    if(i.texHeight.z<0 || (material.flags.w==1 && color.a<material.emissionCutoff.w))discard;
    return color;
}
