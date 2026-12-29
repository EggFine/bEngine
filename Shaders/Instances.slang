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
// What the main camera sees of a part never changes at once. When a part
// takes another level of detail, crosses its draw distance, or its chunk
// comes or goes with a fade, both states are drawn for a while, each with the
// pixels the other leaves out (dissolve in Material.slang). The commands say
// so in the upper bits of the first instance. Out of view and at a cut
// changes are immediate, and a part that does not change costs nothing.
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
    uint stamp; // When its chunk began to come or go with a fade, on the plan's clock, or zero.
};
static const uint Leaving = 8;
static const uint ByError = 16;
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
static const uint MatchAnimation = 1, Moving = 2, SkipOpaque = 4, Window = 8, Reach = 16, Projector = 32;
struct Group
{
    uint kind, flags, rangeFirst, rangeCount;
    uint candidateStart, candidates, variant, receivers;
    uint4 outputs;     // Main view: slot order, prepass, coverage, blend. Otherwise x. ~0 when absent.
    float4 eye;        // Reflections: the reflected eye, and the plane height in w.
    float4 planes[6];
    float4 depthRow;   // The view-projection row giving clip w, for level of detail.
    float4 lod;        // Pixels per unit at unit depth, near plane, pixel error, mode: 0 off, 1 with hysteresis, 2 camera cut.
    float4 window;     // Light-space scale of the window test, largest error of a level for casters that stay put and that move.
    float4 travel;     // The direction light travels, for shadow reach.
    float4x4 light;
    float4 receiverPlanes[18];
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
// Per slot, for the main camera: the level drawn, the one it replaces (bits 3
// to 5) and the latest frame in view (above), then when the change began.
[[vk::binding(2,0)]] RWStructuredBuffer<uint2> levels;
[[vk::binding(3,0)]] StructuredBuffer<Geometry> geometries;
[[vk::binding(4,0)]] StructuredBuffer<Cluster> clusters;
[[vk::binding(5,0)]] StructuredBuffer<uint> materials;
[[vk::binding(6,0)]] StructuredBuffer<Group> groups;
[[vk::binding(7,0)]] StructuredBuffer<Output> outputs;
[[vk::binding(8,0)]] StructuredBuffer<Range> ranges;
[[vk::binding(9,0)]] RWStructuredBuffer<uint2> counts;  // Per element: commands with clusters, and as whole parts.
[[vk::binding(10,0)]] RWStructuredBuffer<uint2> items;  // Per element: slot, and geometry << 3 | changing << 2 | level.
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
    uint sortedCount, sortedLargest;
    uint now, last; // Milliseconds, in this frame and the one before.
    uint4 sortedOutputs[2];
    uint frame, pad0, pad1, pad2;
};
[[vk::push_constant]] ConstantBuffer<Plan> plan;

static const uint Buckets = 8192; // 32 octaves of squared distance from 2^-6, 256 steps each.
static const uint BlockSize = 1024;
static const uint LodStats = 128;  // Stats index of the level of detail counters, after 16 outputs.

uint sortedOutput(uint s) { return plan.sortedOutputs[s/4][s%4]; }

static const uint SlotBits = 22, SlotMask = (1u<<SlotBits)-1;
static const uint Hidden = 4;   // In place of a level: not drawn.
static const uint Fade = 400;   // Milliseconds a change takes, as PartStore::Fade.
static const uint Frames = (1u<<26)-1;

// What a view draws of a part: a level, and while that changes the one it
// replaces. `share` is what the first has of the pixels by now, in 64ths, and
// zero when nothing changes.
struct Shown { uint level, other, share; };
Shown steady(uint level)
{
    Shown s;
    s.level = level; s.other = Hidden; s.share = 0;
    return s;
}
Shown shownOf(uint slot, uint level, bool changing)
{
    if (!changing) return steady(level);
    const uint2 state = levels[slot];
    Shown s;
    s.level = state.x & 7;
    s.other = (state.x >> 3) & 7;
    s.share = clamp((plan.now - state.y)*64/Fade, 1u, 63u);
    return s;
}
// Sort keys and items name the level, or that the slot's state does.
uint pack(uint slot, Shown s) { return slot | (s.share != 0 ? 4u : s.level) << SlotBits; }
uint2 itemOf(uint slot, uint geometry, Shown s) { return uint2(slot, geometry<<3 | (s.share != 0 ? 4u : s.level)); }

// Monotonic in the squared distance, from the float's own bits.
uint bucketOf(uint bits, uint kind)
{
    const uint lowest = 121; // 2^-6
    const uint e = bits >> 23;
    uint b = e < lowest ? 0 : e >= lowest+32 ? Buckets-1 : (e-lowest)*256 + ((bits>>15)&255);
    return kind == FarthestFirst ? Buckets-1-b : b;
}

bool inFrustum(uint g, float3 c, float r)
{
    for (uint k = 0; k < 6; ++k)
        if (dot(groups[g].planes[k], float4(c,1)) < -r) return false;
    return true;
}
bool inReach(uint g, float3 c, float reach)
{
    const float3 d = c - groups[g].eye.xyz;
    return dot(d,d) <= reach*reach;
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
        const bool large = (inst.flags & ByError) == 0 && diameter > maxPixels[i]*hysteresis;
        if (geo.levels[i+1].count == 0 || large || errors[i]*pixelsPerUnit > lod.z*hysteresis) break;
        result = i+1;
    }
    return result;
}

// What the main camera shows of a part in its frustum, given the level it
// should have by its distance, or Hidden.
Shown follow(uint slot, Instance inst, uint wanted, bool followed)
{
    const uint2 state = levels[slot];
    uint current = state.x & 7, previous = (state.x >> 3) & 7, start = state.y;
    const bool leaving = (inst.flags & Leaving) != 0;
    const bool timed = inst.stamp != 0 && plan.now - inst.stamp < Fade;
    if (!followed)
    {
        previous = current = leaving ? Hidden : wanted;
        // Its chunk is on its way in or out, seen from the start or not.
        if (timed)
        {
            if (leaving) previous = wanted; else previous = Hidden;
            start = inst.stamp;
        }
    }
    else if (leaving)
    {
        if (!timed) previous = current = Hidden;
        else if (current != Hidden) { previous = current; current = Hidden; start = inst.stamp; }
    }
    else
    {
        const uint gone = plan.now - start;
        if (current != previous && gone >= Fade) previous = current;
        if (wanted != current)
        {
            if (current == previous) { current = wanted; start = plan.last; }
            // Half way there and back again. Any other change waits its turn.
            else if (wanted == previous) { previous = current; current = wanted; start = plan.now - (Fade - gone); }
        }
    }
    levels[slot] = uint2(current | previous<<3 | (plan.frame & Frames)<<6, start);
    if (current == previous) return steady(current);
    return shownOf(slot, 0, true);
}

uint piecesOf(uint slot, uint geometry, uint level, uint clustered)
{
    const Level l = geometries[geometry].levels[level];
    return clustered != 0 && (instances[slot].flags & Placed) != 0 && l.clusterCount >= 2 ? l.clusterCount : 1;
}
uint2 commandsOf(uint slot, uint geometry, Shown s, uint clustered)
{
    uint2 n = 0;
    if (s.level != Hidden) n += uint2(piecesOf(slot, geometry, s.level, clustered), 1);
    if (s.other != Hidden) n += uint2(piecesOf(slot, geometry, s.other, clustered), 1);
    return n;
}

void writeInOrder(uint o, uint local, bool valid, bool want, uint slot, uint geometry, Shown s)
{
    if (o == ~0u || !valid) return;
    const uint e = outputs[o].element + local;
    counts[e] = want ? commandsOf(slot, geometry, s, outputs[o].clustered) : uint2(0, 0);
    if (want) items[e] = itemOf(slot, geometry, s);
}

// Wave-uniform: every lane of a wave belongs to the same group.
void append(uint o, bool want, float d2, uint slot, Shown s)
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
    keys[outputs[o].sortBase + at] = uint2(bits, pack(slot, s));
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
    for (uint k = 0; k < 4; ++k) values[k] = drawn && level == k ? 1u : 0u;
    values[4] = drawn ? geo.levels[0].count/3 : 0;
    values[5] = drawn ? geo.levels[level].count/3 : 0;
    for (uint k = 0; k < 6; ++k)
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
    uint slot = 0, mat = 0;
    Shown s = steady(0);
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
        if (drawn && placed) drawn = inFrustum(g, c, inst.radius+.38);
        Geometry geo = (Geometry)0;
        if (drawn)
        {
            geo = geometries[inst.geometry];
            const float3 d = c - groups[g].eye.xyz;
            d2 = dot(d,d);
            const uint state = levels[slot].x, had = state & 7;
            const bool followed = groups[g].lod.w != 2 && ((state>>6) + 1 & Frames) == (plan.frame & Frames);
            // Out of reach it returns a little nearer, so nothing comes and goes at the edge.
            float reach = inst.drawDistance + inst.radius + .38;
            if (followed && had == Hidden) reach *= .97;
            const uint wanted = placed && d2 > reach*reach ? Hidden : chooseLevel(g, c, inst, geo, had == Hidden ? 0 : had);
            s = follow(slot, inst, wanted, followed);
            drawn = s.level != Hidden || s.other != Hidden;
        }
        countLevels(drawn, geo, s.level != Hidden ? s.level : s.other & 3);
        const bool solid = drawn && alpha != Blend && alpha != Coverage;
        writeInOrder(outs.x, local, valid, solid, slot, inst.geometry, s);
        append(outs.y, solid && (mat & Prepass) != 0, d2, slot, s);
        append(outs.z, drawn && alpha == Coverage, d2, slot, s);
        append(outs.w, drawn && alpha == Blend, d2, slot, s);
    }
    else if (kind == Reflection)
    {
        drawn = drawn && (inst.flags & Leaving) == 0 && (mat & Reflectable) != 0 && c.y + inst.radius >= groups[g].eye.w - .05;
        const float3 d = c - groups[g].eye.xyz;
        d2 = dot(d,d);
        if (drawn && placed)
        {
            const float limit = min(95.0, inst.radius*190) + inst.radius;
            drawn = inFrustum(g, c, inst.radius+.38) && inReach(g, c, inst.drawDistance+inst.radius+.38) && d2 <= limit*limit;
        }
        if (drawn)
        {
            const Geometry geo = geometries[inst.geometry];
            // Reflections are rippled and filtered: never finer than the second level.
            const uint coarse = geo.levels[2].count != 0 ? 2 : geo.levels[1].count != 0 ? 1 : 0;
            s = steady(max(chooseLevel(g, c, inst, geo, 0), coarse));
        }
        append(outs.x, drawn, d2, slot, s);
    }
    else
    {
        const uint flags = groups[g].flags;
        drawn = drawn && (inst.flags & (SkipShadow|Leaving)) == 0 && (mat & Unlit) == 0 && alpha != Blend;
        if ((flags & MatchAnimation) != 0) drawn = drawn && ((mat & Animated) != 0) == ((flags & Moving) != 0);
        if ((flags & SkipOpaque) != 0) drawn = drawn && alpha != Opaque;
        const float2 at = drawn ? mul(groups[g].light, float4(c,1)).xy : 0;
        // What is too far away to be drawn casts no shadow either.
        if (drawn && placed && (flags & Window) != 0)
            drawn = all(abs(at) <= 1 + (inst.radius+.42)*groups[g].window.x) && inReach(g, c, inst.drawDistance+inst.radius+.38);
        if (drawn && placed && (flags & Reach) != 0) drawn = shadowReaches(g, c, inst.radius+.42);
        if (drawn && placed && (flags & Projector) != 0)
            drawn = inFrustum(g,c,inst.radius+.38) && inReach(g,c,inst.drawDistance+inst.radius+.38);
        // Detail finer than the map's texels need not be drawn, as in shadowLevel.
        uint level = 0;
        if (drawn && placed)
        {
            const float limit = (mat & Animated) != 0 ? groups[g].window.z : groups[g].window.y;
            const float errors[3] = {inst.error0, inst.error1, inst.error2};
            for (uint k = 0; k < 3 && errors[k] < limit && geometries[inst.geometry].levels[k+1].count != 0; ++k) level = k+1;
        }
        writeInOrder(outs.x, local, valid, drawn, slot, inst.geometry, steady(level));
    }
}

groupshared uint scanShared[1024];

// One group per sorted output: bucket starts from bucket counts. Cursors
// were cleared with the counts.
[shader("compute")]
[numthreads(1024,1,1)]
void bucketsMain(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID)
{
    // An empty output has no keys to scatter or order. Classify is
    // complete, so the whole group agrees before the first group barrier.
    if (state[sortedOutput(group.x)*4] == 0) return;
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
    const uint i = a.y & SlotMask, j = b.y & SlotMask; // Same distance: by slot.
    return kind == NearestFirst ? i < j : i > j;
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
    // A singleton already occupies its final rank. Avoid reloading its key.
    if (n > 1)
        for (uint q = start; q < start + n; ++q)
            if (before(sorted[out.sortBase + q], v, out.kind)) ++rank;
    const uint e = out.element + start + rank;
    const uint slot = v.y & SlotMask, geometry = instances[slot].geometry;
    const Shown s = shownOf(slot, v.y >> SlotBits & 3, (v.y >> SlotBits & 4) != 0);
    counts[e] = commandsOf(slot, geometry, s, out.clustered);
    items[e] = itemOf(slot, geometry, s);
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
            const Shown s = shownOf(item.x, item.y & 3, (item.y & 4) != 0);
            ++parts;
            if (s.level != Hidden) triangles += geometries[item.y >> 3].levels[s.level].count/3;
            if (s.other != Hidden) triangles += geometries[item.y >> 3].levels[s.other].count/3;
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
        const uint geometry = item.y >> 3;
        uint slot = item.x, level = item.y & 3, j = c - before;
        bool pieces = expandPrefix[lo] - before > 1;
        if ((item.y & 4) != 0)
        {
            // The commands of the level that comes, then of the one that goes.
            // How far they are goes above the slot, as useDraw reads it.
            const Shown s = shownOf(slot, 0, true);
            const uint own = s.level == Hidden ? 0 : split ? piecesOf(slot, geometry, s.level, out.clustered) : 1;
            uint change = s.share;
            level = s.level;
            if (j >= own) { j -= own; level = s.other; change |= 64; }
            if (s.level == Hidden || s.other == Hidden) change |= 128;
            pieces = split && piecesOf(slot, geometry, level, out.clustered) > 1;
            slot |= change << SlotBits;
        }
        const Level l = geometries[geometry].levels[level];
        if (pieces)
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
