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
    // At an odd edge the two loads coincide, leaving min/max unchanged.
    const float a = source.Load(int3(first,0));
    const float b = source.Load(int3(last.x,first.y,0));
    const float c = source.Load(int3(first.x,last.y,0));
    const float d = source.Load(int3(last,0));
    target[id.xy] = reduce.reverse != 0 ? min(min(a,b),min(c,d)) : max(max(a,b),max(c,d));
}
