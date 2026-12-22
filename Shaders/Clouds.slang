#include "Material.slang"
#include "Environment.slang"
#include "CloudLayer.slang"

struct SkyVertex {float4 clip:SV_Position; float2 xy:TEXCOORD0;};
[shader("vertex")]
SkyVertex vertexMain(uint id:SV_VulkanVertexID){
    SkyVertex o;
    o.clip=float4(id==1?3.:-1.,id==2?3.:-1.,0,1);
    if(id>=3u){
        // 32 x 2 pixel strips. Adjacent columns update different rows so
        // a single phase does not form a long moving horizontal boundary.
        const uint width=576u;
        const uint cols=width/32u;
        const float2 corner[]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
        uint quad=(id-3u)/6u;
        uint phase=quad/(cols*(width/8u));
        uint col=quad%cols;
        uint row=(quad/cols)%(width/8u);
        float2 origin=float2(32u*col,8u*row+2u*((phase+3u*col+row)%4u));
        o.clip.xy=(origin+corner[(id-3u)%6u]*float2(32,2))*(2./float(width))-1.;
    }
    o.xy=o.clip.xy;return o;
}

// The whole sky as a hemisphere: reflections, ambient light, cloud shadows and,
// where no CloudView draws it, the background.
[shader("fragment")]
float4 fragmentMain(SkyVertex input):SV_Target{
    float2 q=input.xy/.994;
    float r2=dot(q,q);
    if(r2>1.027)return float4(0,0,0,1);
    float3 view=normalize(float3(q.x*sqrt(2.-r2),max(0.,1.-r2),q.y*sqrt(2.-r2)));
    // A small, view-independent sample offset breaks up regular shell bands
    // without injecting a different noise pattern on each frame.
    float offset=frac(52.982f*frac(dot(floor(input.clip.xy),float2(.06711056,.00583715))));
    float range;
    // Nothing that reads this shows small steps.
    return marchSky(view,lerp(.5,offset,.48),2./576.,1.7,range);
}
