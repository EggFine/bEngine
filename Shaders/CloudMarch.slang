#include "CloudView.slang"
#include "CloudLayer.slang"

// Whether any of the pixels round this one shows the sky, with some to spare
// so that what a moving edge uncovers has a history already.
bool skyShows(float2 pixel,float3 ray)
{
    if(cloud.drift.w<.5)return true;
    float limit=cloud.depth.x*length(ray)/cloud.depth.w;
    const float2 taps[]={float2(0,0),float2(-5,-5),float2(5,-5),float2(-5,5),float2(5,5),
                         float2(-3,0),float2(3,0),float2(0,-3),float2(0,3)};
    [unroll]for(int i=0;i<9;++i){
        float4 d=(sceneDepth.GatherRed((pixel+taps[i])/cloud.size.xy)-cloud.depth.y)*cloud.depth.z;
        if(any(d<limit))return true;
    }
    return false;
}

struct Marched { float4 sky:SV_Target0; float2 range:SV_Target1; };
[shader("fragment")]
Marched marchMain(float4 position:SV_Position)
{
    Marched o;
    o.sky=float4(0,0,0,-1);o.range=0;
    float2 cell=floor(position.xy);
    float2 pixel=(cell+.5+cloud.phase.xy)*cloud.size.xy/cloud.size.zw;
    float3 ray=rayThrough(pixel);
    float3 view=normalize(ray);
    // Below the horizon there is only haze, which needs no march.
    if(view.y<-.035||!skyShows(pixel,ray))return o;
    // Interleaved gradient noise covers the steps evenly within any 3x3 cells,
    // which is what the resolve looks at. The golden ratio does so over time.
    float offset=frac(52.9829189*frac(dot(cell,float2(.06711056,.00583715)))+cloud.phase.z);
    // Detail as small as a full size pixel: the resolve finds it over time.
    float spread=2.*length(cloud.down.xyz)/cloud.size.y;
    float range;
    o.sky=marchSky(normalize(float3(view.x,max(view.y,.0005),view.z)),offset,spread,cloud.across.w,range);
    o.range=float2(range*.001,0);
    return o;
}
