// GPU culling of indirect draw commands already chosen, by the CPU or by the
// scene culling kernels. Each command's first instance is its part. A command
// is either a whole part, bounded by the sphere in its draw record, or one
// cluster of up to 128 of its triangles, bounded by the cluster's sphere in
// vertex space. Culling only sets instanceCount, so order, pipelines and LOD
// choices stay as recorded.
struct Command
{
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int vertexOffset;
    uint firstInstance;
    uint cluster; // ~0 for a whole part.
};
// Matches DrawRecord in Material.slang.
struct DrawRecord
{
    float4 originHeight;
    float2 placement;
    uint material;
    uint flags;  // Bit 0: the sphere bounds the part, so it may be culled. Others as in Material.slang.
    float4 sphere;
};
[[vk::binding(0,0)]] RWStructuredBuffer<Command> commands;
[[vk::binding(1,0)]] StructuredBuffer<DrawRecord> records;
[[vk::binding(2,0)]] RWStructuredBuffer<uint> visible; // Per part, from the last final test.
[[vk::binding(3,0)]] Texture2D<float> hiz;
struct Cluster
{
    float4 sphere; // Vertex space, before the part's placement.
    uint firstIndex, indexCount, pad0, pad1;
};
[[vk::binding(4,0)]] StructuredBuffer<Cluster> clusters;
[[vk::binding(5,0)]] StructuredBuffer<uint4> draws; // Commands the culling kernels wrote, per output.

struct Cull
{
    float4x4 viewProjection; // The matrix the depth was rendered with.
    uint first, count;
    uint mode;     // 0: draw what was visible last frame. 1: test the rest. 2: final test, records visibility.
                   // 3: view frustum only, for other views such as reflections.
    uint reverse;  // Reverse depth.
    float2 depthSize;
    uint levels;
    uint drawn; // Read the command count from draws[drawn], unless ~0.
};
[[vk::push_constant]] ConstantBuffer<Cull> cull;

bool nearer(float a, float b) { return cull.reverse != 0 ? a >= b : a <= b; }

// The margin covers wind sway and the jitter of temporal sampling.
static const float Margin = .38;
float4 worldSphere(uint index, DrawRecord r)
{
    const uint c = commands[index].cluster;
    if (c == ~0u) return r.sphere;
    const float4 s = clusters[c].sphere;
    // Placed geometry: scale*(cos yaw, sin yaw) and a pivot, as Mesh.hpp documents.
    if (r.originHeight.w < 0)
    {
        const float2 cs = r.placement;
        const float scale = length(cs);
        const float3 p = float3(s.x*cs.x+s.z*cs.y, s.y*scale, s.z*cs.x-s.x*cs.y) + r.originHeight.xyz;
        return float4(p, s.w*scale+Margin);
    }
    return float4(s.xyz, s.w+Margin);
}

bool inFrustum(float4 sphere)
{
    float2 low = 1e9, high = -1e9;
    [unroll] for (uint k = 0; k < 8; ++k)
    {
        const float3 corner = sphere.xyz + sphere.w*float3((k&1)!=0?1:-1,(k&2)!=0?1:-1,(k&4)!=0?1:-1);
        const float4 clip = mul(cull.viewProjection, float4(corner,1));
        if (clip.w <= 1e-4) return true;
        low = min(low, clip.xy/clip.w);
        high = max(high, clip.xy/clip.w);
    }
    return all(high >= -1) && all(low <= 1);
}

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
    const uint count = cull.drawn != ~0u ? draws[cull.drawn].x : cull.count;
    if (id.x >= count) return;
    const uint index = cull.first + id.x;
    const uint p = commands[index].firstInstance & 0x3fffff; // How far a change is lies above, see useDraw in Material.slang.
    const DrawRecord r = records[p];
    const bool cullable = (r.flags & 1u) != 0;
    uint draw = 1;
    if (cullable)
    {
        const float4 sphere = worldSphere(index, r);
        if (cull.mode == 0) draw = visible[p] != 0 && inFrustum(sphere) ? 1u : 0u;
        else if (cull.mode == 1) draw = visible[p] == 0 && unoccluded(sphere) ? 1u : 0u;
        else if (cull.mode == 2)
        {
            draw = unoccluded(sphere) ? 1u : 0u;
            // Cleared before this pass: a part stays visible if any cluster is.
            if (draw != 0) visible[p] = 1;
        }
        else draw = inFrustum(sphere) ? 1u : 0u;
    }
    else if (cull.mode == 1) draw = 0; // Drawn whole in the first phase.
    commands[index].instanceCount = draw;
}
