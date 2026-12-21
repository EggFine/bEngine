// GPU-driven scene command generation. The CPU tests segments of parts
// against each pass and lists the ones it keeps per group; these kernels
// test each part of them, choose its level of detail and write the pass's
// indirect draw commands, one per cluster of the chosen level, or one for the
// whole part. A group is one view (the main camera, a reflection layer, a
// shadow map) and writes one or more outputs, each a list of commands drawn by
// one indirect call with a GPU count.
//
// Outputs in slot order keep the order of the CPU path, so coplanar surfaces
// resolve the same way every frame. Sorted outputs are ordered by distance:
// a counting sort on the bits of the squared distance, then each item ranks
// itself by exact distance and slot inside its bucket, so the order is the
// same every frame however the threads ran.
//
// Kernels, in order: classify, buckets, scatter, order, reduce, finish, expand.

struct DrawRecord
{
    float4 originHeight;
    float2 placement;
    uint material;
    uint flags;
    float4 sphere; // Centre, and radius with the margin for wind and jitter.
};
static const uint Placed = 1, SkipShadow = 2;
struct Instance
{
    float radius;       // Without margins.
    float drawDistance; // Positive for parts whose sphere bounds them.
    uint geometry;
    uint variant;
    float error0, error1, error2; // World-space error of each simplified level.
    uint flags;
};
// Material flags, as PartStore::MaterialFlag.
static const uint AlphaBits = 3, Unlit = 4, Animated = 8, Prepass = 16, Reflectable = 32;
static const uint Opaque = 0, Blend = 2, Coverage = 3;
struct Level { uint first, count, clusterFirst, clusterCount; };
struct Geometry { Level levels[4]; };
struct Cluster
{
    float4 sphere;
    uint firstIndex, indexCount, pad0, pad1;
};
struct Range { uint first, count, start, pad; }; // Slots, and the first candidate in the group.
static const uint MainView = 0, Reflection = 1, Shadow = 2;
// Shadow tests.
static const uint MatchAnimation = 1, Moving = 2, SkipOpaque = 4, Window = 8, Rects = 16, Reach = 32, SunLevels = 64;
struct Group
{
    uint kind, flags, rangeFirst, rangeCount;
    uint candidateStart, candidates, variant, receivers;
    uint4 outputs;     // Main view: slot order, prepass, coverage, blend. Otherwise x. ~0 when absent.
    float4 eye;        // Reflections: the reflected eye, and the plane height in w.
    float4 planes[6];
    float4 depthRow;   // The view-projection row giving clip w, for level of detail.
    float4 lod;        // Pixels per unit at unit depth, near plane, pixel error, mode: 0 off, 1 with hysteresis, 2 camera cut.
    float4 window;     // Light-space scale of the window test, of the rectangle test, rectangle count.
    float4 travel;     // The direction light travels, for shadow reach.
    float4x4 light;
    float4 receiverPlanes[18];
    float4 rects[8];   // Light-space minimum and maximum.
};
static const uint SlotOrder = 0, NearestFirst = 1, FarthestFirst = 2;
struct Output
{
    uint kind, element, size, candidates;
    uint region, capacity, sorted, sortBase;
    uint clustered, group, pad0, pad1;
};
struct Command
{
    uint indexCount, instanceCount, firstIndex;
    int vertexOffset;
    uint firstInstance; // The part's slot.
    uint cluster;       // ~0 for a whole part.
};

[[vk::binding(0,0)]] StructuredBuffer<DrawRecord> records;
[[vk::binding(1,0)]] StructuredBuffer<Instance> instances;
[[vk::binding(2,0)]] RWStructuredBuffer<uint> levels;
[[vk::binding(3,0)]] StructuredBuffer<Geometry> geometries;
[[vk::binding(4,0)]] StructuredBuffer<Cluster> clusters;
[[vk::binding(5,0)]] StructuredBuffer<uint> materials;
[[vk::binding(6,0)]] StructuredBuffer<Group> groups;
[[vk::binding(7,0)]] StructuredBuffer<Output> outputs;
[[vk::binding(8,0)]] StructuredBuffer<Range> ranges;
[[vk::binding(9,0)]] RWStructuredBuffer<uint2> counts;  // Per element: commands with clusters, and as whole parts.
[[vk::binding(10,0)]] RWStructuredBuffer<uint2> items;  // Per element: slot, and geometry << 2 | level.
[[vk::binding(11,0)]] RWStructuredBuffer<uint2> keys;   // Sorted outputs: squared distance bits and item, as appended.
[[vk::binding(12,0)]] RWStructuredBuffer<uint2> sorted; // The same, in order.
[[vk::binding(13,0)]] RWStructuredBuffer<uint> buckets; // Per sorted output: counts, starts, cursors.
[[vk::binding(14,0)]] RWStructuredBuffer<uint2> blocks; // Sums of 1024 elements, then their exclusive prefixes.
[[vk::binding(15,0)]] RWStructuredBuffer<uint> state;   // Per output four: appended, clusters used, both totals.
[[vk::binding(16,0)]] RWStructuredBuffer<uint4> draws;  // Per output: command count, then culling dispatch size.
[[vk::binding(17,0)]] RWStructuredBuffer<Command> commands;
[[vk::binding(18,0)]] RWStructuredBuffer<uint> stats;   // Per output eight: parts, triangles, commands, flags, both totals. Then levels of detail.

struct Plan
{
    uint candidates, groupCount, outputCount, blockCount;
    uint sortedCount, sortedLargest, pad0, pad1;
    uint4 sortedOutputs[2];
};
[[vk::push_constant]] ConstantBuffer<Plan> plan;

static const uint Buckets = 8192; // 32 octaves of squared distance from 2^-6, 256 steps each.
static const uint BlockSize = 1024;
static const uint LodStats = 128;  // Stats index of the level of detail counters, after 16 outputs.

uint sortedOutput(uint s) { return plan.sortedOutputs[s/4][s%4]; }
uint pack(uint slot, uint level) { return slot<<2 | level; }
uint2 itemOf(uint slot, uint geometry, uint level) { return uint2(slot, geometry<<2 | level); }

// Monotonic in the squared distance, from the float's own bits.
uint bucketOf(uint bits, uint kind)
{
    const uint lowest = 121; // 2^-6
    const uint e = bits >> 23;
    uint b = e < lowest ? 0 : e >= lowest+32 ? Buckets-1 : (e-lowest)*256 + ((bits>>15)&255);
    return kind == FarthestFirst ? Buckets-1-b : b;
}

bool inView(uint g, float3 c, float r, float reach)
{
    const float3 d = c - groups[g].eye.xyz;
    if (dot(d,d) > (reach+r)*(reach+r)) return false;
    [unroll] for (uint k = 0; k < 6; ++k)
        if (dot(groups[g].planes[k], float4(c,1)) < -r) return false;
    return true;
}

// As chooseLod in LodSelection.cpp.
uint chooseLevel(uint g, float3 c, Instance inst, Geometry geo, uint previous)
{
    const float4 lod = groups[g].lod;
    if (geo.levels[1].count == 0 || lod.w == 0 || !(inst.radius > 0)) return 0;
    const float depth = dot(groups[g].depthRow, float4(c,1)) - inst.radius;
    if (!(depth > lod.y)) return 0;
    const float pixelsPerUnit = lod.x/depth;
    if (!(pixelsPerUnit > 0)) return 0;
    const float diameter = 2*inst.radius*pixelsPerUnit;
    const float maxPixels[3] = {460, 185, 76};
    const float errors[3] = {inst.error0, inst.error1, inst.error2};
    uint result = 0;
    for (uint i = 0; i < 3; ++i)
    {
        // Re-enter a coarser level only after crossing a 16% dead band.
        const float hysteresis = lod.w == 1 && previous > i ? 1.0 : .84;
        if (geo.levels[i+1].count == 0 || diameter > maxPixels[i]*hysteresis || errors[i]*pixelsPerUnit > lod.z*hysteresis) break;
        result = i+1;
    }
    return result;
}

uint2 commandsOf(uint slot, uint level, uint clustered)
{
    const Instance inst = instances[slot];
    const Level l = geometries[inst.geometry].levels[level];
    const bool split = clustered != 0 && (inst.flags & Placed) != 0 && l.clusterCount >= 2;
    return uint2(split ? l.clusterCount : 1, 1);
}

void writeInOrder(uint o, uint local, bool valid, bool want, uint slot, uint geometry, uint level)
{
    if (o == ~0u || !valid) return;
    const uint e = outputs[o].element + local;
    counts[e] = want ? commandsOf(slot, level, outputs[o].clustered) : uint2(0, 0);
    if (want) items[e] = itemOf(slot, geometry, level);
}

// Wave-uniform: every lane of a wave belongs to the same group.
void append(uint o, bool want, float d2, uint slot, uint level)
{
    if (o == ~0u) return;
    const uint n = WaveActiveCountBits(want);
    if (n == 0) return;
    uint base = 0;
    if (WaveIsFirstLane()) InterlockedAdd(state[o*4], n, base);
    base = WaveReadLaneFirst(base);
    if (!want) return;
    const uint at = base + WavePrefixCountBits(want);
    const uint bits = asuint(d2);
    keys[outputs[o].sortBase + at] = uint2(bits, pack(slot, level));
    InterlockedAdd(buckets[outputs[o].sorted*3*Buckets + bucketOf(bits, outputs[o].kind)], 1);
}

uint findGroup(uint candidate)
{
    uint g = 0;
    for (uint k = 1; k < plan.groupCount; ++k)
        if (candidate >= groups[k].candidateStart) g = k;
    return g;
}

uint slotOf(uint g, uint local)
{
    uint lo = groups[g].rangeFirst, hi = lo + groups[g].rangeCount - 1;
    while (lo < hi)
    {
        const uint mid = (lo + hi + 1)/2;
        if (ranges[mid].start <= local) lo = mid; else hi = mid - 1;
    }
    return ranges[lo].first + local - ranges[lo].start;
}

bool shadowReaches(uint g, float3 c, float r)
{
    const float3 travel = groups[g].travel.xyz;
    for (uint f = 0; f < groups[g].receivers; ++f)
    {
        bool blocked = false;
        for (uint k = 0; k < 6; ++k)
        {
            const float4 p = groups[g].receiverPlanes[f*6+k];
            if (dot(p.xyz, travel) < 0 && dot(p, float4(c,1)) < -r) blocked = true;
        }
        if (!blocked) return true;
    }
    return false;
}

void countLevels(bool drawn, Geometry geo, uint level)
{
    // Parts per level, then source and drawn triangles.
    uint values[6];
    [unroll] for (uint k = 0; k < 4; ++k) values[k] = drawn && level == k ? 1u : 0u;
    values[4] = drawn ? geo.levels[0].count/3 : 0;
    values[5] = drawn ? geo.levels[level].count/3 : 0;
    [unroll] for (uint k = 0; k < 6; ++k)
    {
        const uint sum = WaveActiveSum(values[k]);
        if (WaveIsFirstLane() && sum != 0) InterlockedAdd(stats[LodStats+k], sum);
    }
}

static const uint RowGroups = 65535; // Workgroups per row of the classify dispatch.

[shader("compute")]
[numthreads(64,1,1)]
void classifyMain(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID)
{
    const uint index = (group.y*RowGroups + group.x)*64 + thread.x;
    if (index >= plan.candidates) return; // Whole waves: candidates is a multiple of 64.
    const uint g = findGroup(index);
    const uint local = index - groups[g].candidateStart;
    const bool valid = local < groups[g].candidates;
    const uint kind = groups[g].kind;
    const uint4 outs = groups[g].outputs;
    uint slot = 0, level = 0, mat = 0;
    bool drawn = valid;
    float3 c = 0;
    Instance inst = (Instance)0;
    if (valid)
    {
        slot = slotOf(g, local);
        const DrawRecord r = records[slot];
        inst = instances[slot];
        mat = materials[r.material];
        c = r.sphere.xyz;
        drawn = inst.variant == 0 || (inst.variant & groups[g].variant) != 0;
    }
    const bool placed = (inst.flags & Placed) != 0;
    const uint alpha = mat & AlphaBits;
    float d2 = 0;
    if (kind == MainView)
    {
        if (drawn && placed) drawn = inView(g, c, inst.radius+.38, inst.drawDistance);
        Geometry geo = (Geometry)0;
        if (drawn)
        {
            geo = geometries[inst.geometry];
            level = chooseLevel(g, c, inst, geo, levels[slot]);
            levels[slot] = level;
            const float3 d = c - groups[g].eye.xyz;
            d2 = dot(d,d);
        }
        countLevels(drawn, geo, level);
        const bool solid = drawn && alpha != Blend && alpha != Coverage;
        writeInOrder(outs.x, local, valid, solid, slot, inst.geometry, level);
        append(outs.y, solid && (mat & Prepass) != 0, d2, slot, level);
        append(outs.z, drawn && alpha == Coverage, d2, slot, level);
        append(outs.w, drawn && alpha == Blend, d2, slot, level);
    }
    else if (kind == Reflection)
    {
        drawn = drawn && (mat & Reflectable) != 0 && c.y + inst.radius >= groups[g].eye.w - .05;
        const float3 d = c - groups[g].eye.xyz;
        d2 = dot(d,d);
        if (drawn && placed)
        {
            const float limit = min(95.0, inst.radius*190) + inst.radius;
            drawn = inView(g, c, inst.radius+.38, inst.drawDistance) && d2 <= limit*limit;
        }
        if (drawn)
        {
            const Geometry geo = geometries[inst.geometry];
            // Reflections are rippled and filtered: never finer than the second level.
            const uint coarse = geo.levels[2].count != 0 ? 2 : geo.levels[1].count != 0 ? 1 : 0;
            level = max(chooseLevel(g, c, inst, geo, 0), coarse);
        }
        append(outs.x, drawn, d2, slot, level);
    }
    else
    {
        const uint flags = groups[g].flags;
        drawn = drawn && (inst.flags & SkipShadow) == 0 && (mat & Unlit) == 0 && alpha != Blend;
        if ((flags & MatchAnimation) != 0) drawn = drawn && ((mat & Animated) != 0) == ((flags & Moving) != 0);
        if ((flags & SkipOpaque) != 0) drawn = drawn && alpha != Opaque;
        const float2 at = drawn ? mul(groups[g].light, float4(c,1)).xy : 0;
        if (drawn && placed && (flags & Window) != 0)
            drawn = all(abs(at) <= 1 + (inst.radius+.42)*groups[g].window.x);
        if (drawn && (flags & Rects) != 0)
        {
            const float r = (inst.radius+.42)*groups[g].window.y;
            const float4 q = float4(at-r, at+r);
            bool over = false;
            for (uint k = 0; k < uint(groups[g].window.z); ++k)
            {
                const float4 b = groups[g].rects[k];
                over = over || (q.x <= b.z && q.z >= b.x && q.y <= b.w && q.w >= b.y);
            }
            drawn = over;
        }
        if (drawn && placed && (flags & Reach) != 0) drawn = shadowReaches(g, c, inst.radius+.42);
        // The district covers hundreds of metres in one shadow atlas, so
        // sub-texel foliage details need not be rasterized at full detail.
        if (drawn && placed && (flags & SunLevels) != 0 && geometries[inst.geometry].levels[1].count != 0 && inst.error0 < .035) level = 1;
        writeInOrder(outs.x, local, valid, drawn, slot, inst.geometry, level);
    }
}

groupshared uint scanShared[1024];

// One group per sorted output: bucket starts from bucket counts. Cursors
// were cleared with the counts.
[shader("compute")]
[numthreads(1024,1,1)]
void bucketsMain(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID)
{
    const uint base = group.x*3*Buckets;
    const uint per = Buckets/1024;
    const uint t = thread.x;
    uint n[Buckets/1024];
    uint sum = 0;
    for (uint k = 0; k < per; ++k)
    {
        n[k] = buckets[base + t*per + k];
        sum += n[k];
    }
    scanShared[t] = sum;
    GroupMemoryBarrierWithGroupSync();
    for (uint offset = 1; offset < 1024; offset <<= 1)
    {
        const uint v = t >= offset ? scanShared[t-offset] : 0;
        GroupMemoryBarrierWithGroupSync();
        scanShared[t] += v;
        GroupMemoryBarrierWithGroupSync();
    }
    uint running = scanShared[t] - sum;
    for (uint k = 0; k < per; ++k)
    {
        buckets[base + Buckets + t*per + k] = running;
        running += n[k];
    }
}

// Each appended item to its bucket. Elements past the items get no commands.
[shader("compute")]
[numthreads(256,1,1)]
void scatterMain(uint3 id : SV_DispatchThreadID)
{
    const uint o = sortedOutput(id.y);
    const Output out = outputs[o];
    const uint l = id.x;
    if (l >= out.candidates) return;
    if (l < state[o*4])
    {
        const uint2 key = keys[out.sortBase + l];
        const uint base = out.sorted*3*Buckets;
        const uint b = bucketOf(key.x, out.kind);
        uint at;
        InterlockedAdd(buckets[base + 2*Buckets + b], 1, at);
        sorted[out.sortBase + buckets[base + Buckets + b] + at] = key;
    }
    else counts[out.element + l] = uint2(0, 0);
}

bool before(uint2 a, uint2 b, uint kind)
{
    if (a.x != b.x) return kind == NearestFirst ? a.x < b.x : a.x > b.x;
    return kind == NearestFirst ? a.y < b.y : a.y > b.y; // Same distance: by slot.
}

// Each item counts the items of its bucket that go before it, so a bucket
// of many equal distances is ordered in parallel. Keys are unique, and so
// are the places.
[shader("compute")]
[numthreads(256,1,1)]
void orderMain(uint3 id : SV_DispatchThreadID)
{
    const uint o = sortedOutput(id.y);
    const Output out = outputs[o];
    if (id.x >= state[o*4]) return;
    const uint2 v = sorted[out.sortBase + id.x];
    const uint base = out.sorted*3*Buckets;
    const uint b = bucketOf(v.x, out.kind);
    const uint start = buckets[base + Buckets + b], n = buckets[base + b];
    uint rank = 0;
    for (uint q = start; q < start + n; ++q)
        if (before(sorted[out.sortBase + q], v, out.kind)) ++rank;
    const uint e = out.element + start + rank;
    const uint slot = v.y >> 2;
    counts[e] = commandsOf(slot, v.y & 3, out.clustered);
    items[e] = itemOf(slot, instances[slot].geometry, v.y & 3);
}

uint outputOf(uint element)
{
    uint o = 0;
    for (uint k = 1; k < plan.outputCount; ++k)
        if (element >= outputs[k].element) o = k;
    return o;
}

groupshared uint2 sumShared[256];

uint2 elementCount(uint e, Output out)
{
    return e - out.element < out.candidates ? counts[e] : uint2(0, 0);
}

// Sums of each block of 1024 elements. Blocks never straddle two outputs.
[shader("compute")]
[numthreads(256,1,1)]
void reduceMain(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID)
{
    const uint first = group.x*BlockSize;
    const uint o = outputOf(first);
    const Output out = outputs[o];
    // Sorted outputs hold their items first: later blocks are empty.
    if (out.kind != SlotOrder && first - out.element >= state[o*4])
    {
        if (thread.x == 0) blocks[group.x] = uint2(0, 0);
        return;
    }
    uint2 sum = 0;
    for (uint k = 0; k < 4; ++k) sum += elementCount(first + thread.x*4 + k, out);
    sumShared[thread.x] = sum;
    GroupMemoryBarrierWithGroupSync();
    for (uint half = 128; half > 0; half >>= 1)
    {
        if (thread.x < half) sumShared[thread.x] += sumShared[thread.x + half];
        GroupMemoryBarrierWithGroupSync();
    }
    if (thread.x == 0) blocks[group.x] = sumShared[0];
}

groupshared uint2 finishShared[1024];

// One group: block prefixes, then each output's totals. Clusters are used
// when all of them fit; otherwise each part is drawn whole, which always
// fits unless the output's region is smaller than its candidates.
[shader("compute")]
[numthreads(1024,1,1)]
void finishMain(uint3 thread : SV_GroupThreadID)
{
    const uint t = thread.x;
    const uint per = (plan.blockCount + 1023)/1024;
    uint2 sum = 0;
    for (uint k = 0; k < per; ++k)
    {
        const uint b = t*per + k;
        if (b < plan.blockCount) sum += blocks[b];
    }
    finishShared[t] = sum;
    GroupMemoryBarrierWithGroupSync();
    for (uint offset = 1; offset < 1024; offset <<= 1)
    {
        const uint2 v = t >= offset ? finishShared[t-offset] : uint2(0, 0);
        GroupMemoryBarrierWithGroupSync();
        finishShared[t] += v;
        GroupMemoryBarrierWithGroupSync();
    }
    uint2 running = finishShared[t] - sum;
    for (uint k = 0; k < per; ++k)
    {
        const uint b = t*per + k;
        if (b >= plan.blockCount) break;
        const uint2 n = blocks[b];
        blocks[b] = running;
        running += n;
    }
    if (t == 1023) blocks[plan.blockCount] = finishShared[1023];
    AllMemoryBarrierWithGroupSync();
    if (t >= plan.outputCount) return;
    const Output out = outputs[t];
    const uint2 total = blocks[(out.element + out.size)/BlockSize] - blocks[out.element/BlockSize];
    const bool split = total.x <= out.capacity;
    const uint drawn = split ? total.x : min(total.y, out.capacity);
    state[t*4+1] = split ? 1 : 0;
    state[t*4+2] = total.x;
    state[t*4+3] = total.y;
    draws[t] = uint4(drawn, (drawn + 63)/64, 1, 1);
    stats[t*8+2] = drawn;
    stats[t*8+3] = (split ? 0u : 1u) | (total.y > out.capacity ? 2u : 0u);
    stats[t*8+4] = total.x;
    stats[t*8+5] = total.y;
}

groupshared uint expandPrefix[1024]; // Inclusive command counts of the block's elements.
groupshared uint expandSums[256];

Command command(uint indexCount, uint firstIndex, uint slot, uint cluster)
{
    Command c;
    c.indexCount = indexCount;
    c.instanceCount = 1;
    c.firstIndex = firstIndex;
    c.vertexOffset = 0;
    c.firstInstance = slot;
    c.cluster = cluster;
    return c;
}

// Writes the commands of a block of 1024 elements at their output's offset.
// The group shares them out, so one part with hundreds of clusters does not
// hold up the rest.
[shader("compute")]
[numthreads(256,1,1)]
void expandMain(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID)
{
    const uint first = group.x*BlockSize;
    const uint o = outputOf(first);
    const Output out = outputs[o];
    if (out.kind != SlotOrder && first - out.element >= state[o*4]) return;
    const bool split = state[o*4+1] != 0;
    // Blocks without commands: the prefix after the block is the same.
    const uint2 inBlock = blocks[group.x+1] - blocks[group.x];
    if ((split ? inBlock.x : inBlock.y) == 0) return;
    const uint t = thread.x;
    uint n[4];
    uint sum = 0, parts = 0, triangles = 0;
    for (uint k = 0; k < 4; ++k)
    {
        const uint2 c = elementCount(first + t*4 + k, out);
        n[k] = split ? c.x : c.y;
        sum += n[k];
        if (c.y != 0)
        {
            const uint2 item = items[first + t*4 + k];
            ++parts;
            triangles += geometries[item.y >> 2].levels[item.y & 3].count/3;
        }
    }
    expandSums[t] = sum;
    GroupMemoryBarrierWithGroupSync();
    for (uint offset = 1; offset < 256; offset <<= 1)
    {
        const uint v = t >= offset ? expandSums[t-offset] : 0;
        GroupMemoryBarrierWithGroupSync();
        expandSums[t] += v;
        GroupMemoryBarrierWithGroupSync();
    }
    uint running = expandSums[t] - sum;
    for (uint k = 0; k < 4; ++k)
    {
        running += n[k];
        expandPrefix[t*4+k] = running;
    }
    GroupMemoryBarrierWithGroupSync();
    const uint total = expandPrefix[1023];
    const uint2 bases = blocks[group.x] - blocks[out.element/BlockSize];
    const uint base = split ? bases.x : bases.y;
    for (uint c = t; c < total && base + c < out.capacity; c += 256)
    {
        // The element whose commands include c: the first with a larger prefix.
        uint lo = 0, hi = 1023;
        while (lo < hi)
        {
            const uint mid = (lo + hi)/2;
            if (expandPrefix[mid] > c) hi = mid; else lo = mid + 1;
        }
        const uint before = lo != 0 ? expandPrefix[lo-1] : 0;
        const uint2 item = items[first + lo];
        const uint slot = item.x;
        const Level l = geometries[item.y >> 2].levels[item.y & 3];
        const uint j = c - before;
        if (expandPrefix[lo] - before > 1)
        {
            const Cluster cluster = clusters[l.clusterFirst + j];
            commands[out.region + base + c] = command(cluster.indexCount, cluster.firstIndex, slot, l.clusterFirst + j);
        }
        else commands[out.region + base + c] = command(l.count, l.first, slot, ~0u);
    }
    parts = WaveActiveSum(parts);
    triangles = WaveActiveSum(triangles);
    if (WaveIsFirstLane() && parts != 0)
    {
        InterlockedAdd(stats[o*8], parts);
        InterlockedAdd(stats[o*8+1], triangles);
    }
}
