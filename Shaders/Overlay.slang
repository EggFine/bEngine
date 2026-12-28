struct Sprite
{
    float4 rect;
    float4 uvRect;
    float4 screen;
    float4 tint;
    float4 effect;
};

[[vk::push_constant]] ConstantBuffer<Sprite> sprite;
[[vk::binding(0,0)]] Sampler2D atlas;

struct Quad
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[shader("vertex")]
// All quads start at vertex zero. No BaseVertex / DrawParameters capability is needed.
Quad vertexMain(uint id : SV_VulkanVertexID)
{
    const float2 corners[6] = {float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
    float2 p = corners[id];
    Quad o;
    o.position = float4((sprite.rect.xy+p*sprite.rect.zw)*2-1,0,1);
    o.uv = sprite.uvRect.xy + p*sprite.uvRect.zw;
    return o;
}

float4 sampleAtlas(float2 uv)
{
    float4 c = atlas.Sample(uv);
    if (sprite.screen.z > 0) c.rgb = pow(c.rgb,1.0/2.2);
    return float4(c.rgb*c.a,c.a);
}

[shader("fragment")]
float4 fragmentMain(Quad input) : SV_Target
{
    // Solid, premultiplied HUD rectangles need no atlas texel.
    if (sprite.effect.w == -1) return float4(sprite.tint.rgb*sprite.tint.a,sprite.tint.a);
    float2 dx = 0.25*ddx(input.uv);
    float2 dy = 0.25*ddy(input.uv);
    return 0.25 * (sampleAtlas(input.uv-dx-dy) + sampleAtlas(input.uv+dx-dy) +
                   sampleAtlas(input.uv-dx+dy) + sampleAtlas(input.uv+dx+dy));
}
