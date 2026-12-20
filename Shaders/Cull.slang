// GPU occlusion culling of indirect draw commands the CPU has already chosen.
// Each command's first instance is its part, whose draw record holds a world
// bounding sphere. Culling only sets instanceCount, so order, pipelines and
// LOD choices stay as recorded.
struct Command
{
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int vertexOffset;
    uint firstInstance;
};
// Matches DrawRecord in Material.slang.
struct DrawRecord
{
    float4 originHeight;
    float2 placement;
    uint material;
    uint flags;  // Bit 0: the sphere bounds the part, so it may be culled.
    float4 sphere;
};
[[vk::binding(0,0)]] RWStructuredBuffer<Command> commands;
[[vk::binding(1,0)]] StructuredBuffer<DrawRecord> records;
[[vk::binding(2,0)]] RWStructuredBuffer<uint> visible; // Per part, from the last final test.
[[vk::binding(3,0)]] Texture2D<float> hiz;

struct Cull
{
    float4x4 viewProjection; // The matrix the depth was rendered with.
    uint first, count;
    uint mode;     // 0: draw what was visible last frame. 1: test the rest. 2: final test, records visibility.
    uint reverse;  // Reverse depth.
    float2 depthSize;
    uint levels;
    uint pad;
};
[[vk::push_constant]] ConstantBuffer<Cull> cull;

bool nearer(float a, float b) { return cull.reverse != 0 ? a >= b : a <= b; }

// True unless the sphere's screen rectangle lies wholly behind the pyramid.
bool unoccluded(float4 sphere)
{
    float2 low = 1e9, high = -1e9;
    float closest = cull.reverse != 0 ? 0.0 : 1.0;
    [unroll] for (uint k = 0; k < 8; ++k)
    {
        const float3 corner = sphere.xyz + sphere.w*float3((k&1)!=0?1:-1,(k&2)!=0?1:-1,(k&4)!=0?1:-1);
        const float4 clip = mul(cull.viewProjection, float4(corner,1));
        if (clip.w <= 1e-4) return true; // Reaches the camera plane.
        const float3 ndc = clip.xyz/clip.w;
        low = min(low, ndc.xy);
        high = max(high, ndc.xy);
        closest = cull.reverse != 0 ? max(closest, ndc.z) : min(closest, ndc.z);
    }
    if (any(high < -1) || any(low > 1)) return false;
    if (cull.reverse != 0 ? closest >= 1 : closest <= 0) return true;
    // Pixels, with one pixel of margin for jitter and rounding.
    const float2 first = max((clamp(low,-1,1)*.5+.5)*cull.depthSize-1, 0);
    const float2 last = min((clamp(high,-1,1)*.5+.5)*cull.depthSize+1, cull.depthSize-1);
    // Level L texels cover 2^(L+1) pixels, so the rectangle spans at most two of them.
    const float extent = max(max(last.x-first.x, last.y-first.y), 1);
    const uint level = min(uint(max(int(ceil(log2(extent)))-1, 0)), cull.levels-1);
    const int2 a = int2(first) >> (level+1);
    const int2 b = int2(last) >> (level+1);
    float farthest = cull.reverse != 0 ? 1.0 : 0.0;
    for (int y = a.y; y <= b.y; ++y)
        for (int x = a.x; x <= b.x; ++x)
        {
            const float d = hiz.Load(int3(x,y,level));
            farthest = cull.reverse != 0 ? min(farthest,d) : max(farthest,d);
        }
    return nearer(closest, farthest);
}

[shader("compute")]
[numthreads(64,1,1)]
void cullMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= cull.count) return;
    const uint index = cull.first + id.x;
    const uint p = commands[index].firstInstance;
    const DrawRecord r = records[p];
    const bool cullable = (r.flags & 1u) != 0;
    uint draw = 1;
    if (cull.mode == 0) draw = cullable ? visible[p] : 1u;
    else if (cull.mode == 1) draw = cullable && visible[p] == 0 && unoccluded(r.sphere) ? 1u : 0u;
    else if (cullable)
    {
        draw = unoccluded(r.sphere) ? 1u : 0u;
        visible[p] = draw;
    }
    commands[index].instanceCount = draw;
}
