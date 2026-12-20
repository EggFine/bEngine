#include "Material.slang"
#include "Environment.slang"
struct RainFrame {
    float4x4 viewProjection;
    float4 surface;
    float4 eyeTime;
    float4 screen;
    float4 unused;
};
[[vk::push_constant]] ConstantBuffer<RainFrame> rainFrame;
struct Streak {
    float4 clip:SV_Position;
    float2 uv:TEXCOORD0;
    float4 optics:TEXCOORD1;
    float3 world:TEXCOORD2;
};
float dropHash(uint i){
    i^=i>>16;i*=0x7feb352du;i^=i>>15;i*=0x846ca68bu;i^=i>>16;
    return float(i>>8)*(1./16777216.);
}

[shader("vertex")]
Streak vertexMain(uint id:SV_VulkanVertexID){
    const float2 corners[]={float2(-1,0),float2(1,0),float2(-1,1),float2(-1,1),float2(1,0),float2(1,1)};
    float2 uv=corners[id%6];
    uint index=id/6;
    float3 seed=float3(dropHash(7*index+1),dropHash(7*index+2),dropHash(7*index+3));
    float weight=dropHash(7*index+4),shutter=dropHash(7*index+5);
    float t=rainFrame.eyeTime.w;
    // Two nested precipitation volumes. Both are anchored to the world
    // and fade to zero before a drop wraps to the opposite face.
    bool nearField=(index%3u)==0u;
    float3 extent=nearField?float3(12,12,12):float3(32,24,32);
    float diameter=weight*weight;
    float fall=5.6+3.9*diameter;
    float drag=nearField?.140625:.1875;
    float2 advect=lighting.flow.xy*drag;
    float3 eye=rainFrame.eyeTime.xyz;
    float wave=seed.z*17.+seed.x*49.+t*1.37;
    float2 gust=float2(sin(wave),cos(wave*.78))*(.18-.12*diameter);
    float3 traveled=float3(advect.x+gust.x,-t*fall,advect.y+gust.y);
    float3 rel=(frac(seed+(traveled-eye)/extent+.5)-.5)*extent;
    float dist=max(.01,length(rel));
    float2 horizontal=lighting.flow.zw*drag+float2(cos(wave),-.78*sin(.78*wave))*(.247-.164*diameter);
    float3 velocity=float3(horizontal.x,-fall,horizontal.y);
    float3 across=cross(rel,velocity);
    across*=rsqrt(max(dot(across,across),.00001));
    float nearBlur=1.-smoothstep(.68,2.1,dist);
    float widthPx=.69+.19*diameter+2.6*nearBlur;
    float radius=max(dist*widthPx/rainFrame.screen.y,.00038+.00029*diameter);
    float exposure=lerp(.0052,.0136,shutter)*(.7+.3*diameter);
    float3 p=eye+rel+uv.x*radius*across-(uv.y-.5)*exposure*velocity;
    float reach=nearField?smoothstep(.41,1.25,dist)*(1.-smoothstep(3.6,5.95,dist)):
        smoothstep(2.65,5.8,dist)*(1.-smoothstep(9.6,15.92,dist));
    float wrap=1.-smoothstep(.38,.499,abs(rel.y)/extent.y);
    float energy=lerp(.055,.197,diameter)*(.52+.48*rainFrame.surface.x);
    energy*=reach*wrap*(1.-.79*nearBlur)*lerp(1.,.63,shutter);
    Streak o;
    o.clip=mul(rainFrame.viewProjection,float4(p,1));
    o.uv=uv;o.world=p;
    o.optics=float4(energy,nearBlur,diameter,dropHash(7*index+6));
    return o;
}
struct RainOutput {
    float4 color:SV_Target0;
#ifdef RAIN_MOTION_TARGET
    float4 motion:SV_Target1;
#endif
};
[shader("fragment")]
RainOutput fragmentMain(Streak i){
    RainOutput o;
    float a=i.optics.x;
    if(a<.001)discard;
    if(lighting.gridSize.w>.5){
        float3 index=(i.world-lighting.gridMin.xyz)/lighting.gridMin.w;
        float3 uv=(clamp(index,0.,lighting.gridSize.xyz-1.)+.5)/lighting.gridSize.xyz;
        uv.y=(1.+uv.y)/3.;
        float exposed=indirectGrid.SampleLevel(uv,0.).a;
        a*=smoothstep(.16,.68,exposed);
    }
    float d=abs(i.uv.x);
    float core=exp2(-(6.-3.*i.optics.y)*d*d);
    float tail=smoothstep(.0,.09,i.uv.y)*(1.-smoothstep(.16,1.,i.uv.y));
    float glint=exp(-74.*(i.uv.y-.23)*(i.uv.y-.23));
    float3 view=normalize(i.world-rainFrame.eyeTime.xyz);
    float3 light=skyIrradiance()*(1.05+.83*i.optics.w)+weatherSun(i.world)*(.028+.16*pow(saturate(dot(view,lighting.sun.xyz)),8));
    [loop]for(int j=0;j<int(lighting.localCount.x);++j){
        float4 lamp=lighting.lights[j].positionRadius;
        float3 delta=lamp.xyz-i.world;
        float d2=dot(delta,delta);
        float f=saturate(1.-d2/(lamp.w*lamp.w))*spotCone(lighting.lights[j].spot,delta);
        light+=lighting.lights[j].colorIntensity.rgb*(lighting.lights[j].colorIntensity.w*f*f/(.62+d2));
    }
    o.color=float4(light,a*core*(tail+glint*.45*i.optics.z));
#ifdef RAIN_MOTION_TARGET
    o.motion=0; // Preserve the motion of the surface seen through the drop.
#endif
    return o;
}
