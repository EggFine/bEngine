// One level of the hierarchical depth pyramid. Each texel keeps the farthest
// depth of the texels it covers below it: the depth buffer for level 0, the
// previous level otherwise. Levels round up, so the last texel of an odd row
// covers a single source texel and nothing is left out.
[[vk::binding(0,0)]] Texture2D<float> source;
[[vk::binding(1,0)]] RWTexture2D<float> target;

struct Reduce
{
    uint2 sourceSize;
    uint2 targetSize;
    uint reverse; // Reverse depth: nearer is larger, so the farthest is the minimum.
};
[[vk::push_constant]] ConstantBuffer<Reduce> reduce;

[shader("compute")]
[numthreads(8,8,1)]
void hizMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= reduce.targetSize)) return;
    const uint2 first = id.xy*2;
    const uint2 last = min(first+1, reduce.sourceSize-1);
    float farthest = reduce.reverse != 0 ? 1.0 : 0.0;
    for (uint y = first.y; y <= last.y; ++y)
        for (uint x = first.x; x <= last.x; ++x)
        {
            const float d = source.Load(int3(x,y,0));
            farthest = reduce.reverse != 0 ? min(farthest,d) : max(farthest,d);
        }
    target[id.xy] = farthest;
}
