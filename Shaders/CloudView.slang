// Clouds the camera sees directly. CloudMarch marches some of the pixels each
// frame, at places and depths that change every frame. CloudResolve
// gathers them into a full size picture that follows the clouds as they drift
// and as the camera moves. Both sit on the unjittered projection.
#include "Material.slang"
#include "Environment.slang"

struct CloudFrame
{
    float4 across, down, ahead; // World ray through a pixel: across*x + down*y + ahead, one metre deep, in clip space.
                                // across.w: how far the march stretches its steps.
    float4 size;                // Full size, marched size.
    float4 phase;               // Where in its pixel a marched ray goes, the step offset, and the most samples kept.
    float4 drift;               // How far the wind has carried the clouds since the last frame; no history; depth is readable.
    float4 depth;               // Distance = x*length(ray)/((depth-y)*z). W: anything farther may be sky.
};
[[vk::push_constant]] ConstantBuffer<CloudFrame> cloud;
[[vk::binding(0,0)]] Sampler2D sceneDepth;
[[vk::binding(1,0)]] Sampler2D marched;      // Sky and transmission, negative where nothing was marched.
[[vk::binding(2,0)]] Sampler2D marchedRange; // Kilometres to the cloud that shows.
[[vk::binding(3,0)]] Sampler2D history;
[[vk::binding(4,0)]] Sampler2D historyWeight; // Kilometres, and how many samples the history holds.

float3 rayThrough(float2 pixel)
{
    float2 clip=pixel/cloud.size.xy*2-1;
    return cloud.across.xyz*clip.x+cloud.down.xyz*clip.y+cloud.ahead.xyz;
}
