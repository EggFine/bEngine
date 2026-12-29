struct PostFrame
{
    float4x4 clipToPrevious;
    float4 render;     // internal size, jitter (W becomes scene white in HDR after motion)
    float4 output;     // display size, exposure EV, HUD enabled
    float4 flags;      // output transfer, reset / peak nits, debug motion, daylight / UI white nits
    float4 custom;
};
[[vk::push_constant]] ConstantBuffer<PostFrame> post;
[[vk::binding(0,0)]] Sampler2D first;
[[vk::binding(1,0)]] Sampler2D second;

[shader("vertex")]
float4 vertexMain(uint id : SV_VulkanVertexID) : SV_Position
{
    return float4(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0, 0, 1);
}

[shader("fragment")]
float2 motionMain(float4 position : SV_Position) : SV_Target
{
    if (post.flags.y > 0) return 0;
    float2 uv = position.xy/post.render.xy;
    float depth = first.SampleLevel(uv,0).x;
    if (depth<=0.0 || depth>=1.0) return 0;
    float2 clip = (position.xy-post.render.zw)/post.render.xy*2-1;
    float4 last = mul(post.clipToPrevious,float4(clip,depth,1));
    if (last.w<=0.00001) return 0;
    return clamp((last.xy/last.w-clip)*0.5,-1.0,1.0)*post.render.xy;
}

float3 curve(float3 c)
{
    return saturate((c*(2.51*c+0.03))/(c*(2.43*c+0.59)+0.14));
}

// Diffuse white and display peak have independent roles. The toe remains
// anchored at zero, while mid-grey is visible under a bright HDR surround.
float3 displayTone(float3 c)
{
    if(post.flags.x<2)return curve(c);
    float paper=clamp(post.render.w,100.,min(400.,post.flags.y));
    float luma=dot(c,float3(.2126,.7152,.0722));
    float3 exposed=max(c,0.)*exp2(.23*(1.-smoothstep(.025,.54,luma)));
    float3 base=curve(exposed)*paper;
    float brightest=max(exposed.r,max(exposed.g,exposed.b));
    float over=max(0.,brightest-.75);
    float gain=1.-exp(-.31*over*over/(over+.58));
    return base+(post.flags.y-paper)*gain*(exposed/max(brightest,.001));
}

float3 encodePQ(float3 nits)
{
    float3 x=pow(saturate(nits*.0001),2610.0/16384.0);
    return pow((3424.0/4096.0+(2413.0/128.0)*x)/(1+(2392.0/128.0)*x),2523.0/32.0);
}

[shader("fragment")]
float4 toneMain(float4 position : SV_Position) : SV_Target
{
    float2 uv = position.xy/post.output.xy;
    float3 color = max(first.SampleLevel(uv,0).rgb,0);
    if (post.flags.z>0)
    {
        float2 mv = second.SampleLevel(uv,0).xy;
        color = float3(0.45 + clamp(mv*0.027,-0.45,0.55),saturate(length(mv)*0.06));
    }
    else
    {
        float exposure = exp2(post.output.z + lerp(1.34,-0.04,saturate(post.flags.w)));
        float3 bloom = 0;
        const float2 taps[] = {float2(1,0),float2(-1,0),float2(0,1),float2(0,-1),
                               float2(2,2),float2(-2,2),float2(2,-2),float2(-2,-2)};
        [unroll] for (int i=0;i<8;i++)
        {
            float3 tap = first.SampleLevel(uv+taps[i]*2.7/post.output.xy,0).rgb*exposure;
            bloom += min(max(tap-1.25,0),4.0);
        }
        color = displayTone(color*exposure + bloom*0.012);
        color *= 1-0.46*dot(uv-0.5,uv-0.5);
    }
    if (post.flags.x==1) color = pow(max(color,0),1.0/2.2);
    return float4(color,1);
}

float4 composeDisplay(float3 scene,float4 ui,float2 uv)
{
    if (post.flags.x==1) scene = pow(max(scene,0),2.2);
    float shade = 1-post.output.w*0.86*(1-smoothstep(0.028,0.144,min(uv.y,1-uv.y)));
    float3 color = scene*shade*(1-ui.a)+ui.rgb*(post.flags.x>=2?post.flags.w:1);
    if(post.flags.x==2) {
        // The HDR10 swapchain expects BT.2020 primaries and the ST 2084 EOTF.
        float3 wide=float3(dot(color,float3(.627404,.329283,.043313)),
                           dot(color,float3(.069097,.919540,.011363)),
                           dot(color,float3(.016391,.088013,.895596)));
        color=encodePQ(clamp(wide,0,post.flags.y));
    } else if(post.flags.x==3) {
        color=clamp(color,0,post.flags.y)/80.0;
    } else if (post.flags.x==1) color = pow(max(color,0),1.0/2.2);
    return float4(color,1);
}

[shader("fragment")]
float4 combineMain(float4 position : SV_Position) : SV_Target
{
    float2 uv=position.xy/post.output.xy;
    float4 ui=0;
    if(post.output.w>0.)ui=second.SampleLevel(uv,0);
    return composeDisplay(first.SampleLevel(uv,0).rgb,ui,uv);
}
