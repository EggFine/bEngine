#include "CloudView.slang"

// Catmull-Rom through five bilinear taps, so that history resampled every
// frame while the camera turns stays sharp.
float4 sharpHistory(float2 uv)
{
    float2 size=cloud.size.xy;
    float2 at=uv*size;
    float2 middle=floor(at-.5)+.5;
    float2 f=at-middle;
    float2 w0=f*(-.5+f*(1.-.5*f)),w1=1.+f*f*(-2.5+1.5*f),w2=f*(.5+f*(2.-1.5*f)),w3=f*f*(-.5+.5*f);
    float2 w12=w1+w2;
    float2 p0=(middle-1.)/size,p3=(middle+2.)/size,p12=(middle+w2/w12)/size;
    float a=w12.x*w0.y,b=w0.x*w12.y,c=w12.x*w12.y,d=w3.x*w12.y,e=w12.x*w3.y;
    float4 sum=history.SampleLevel(float2(p12.x,p0.y),0)*a+history.SampleLevel(float2(p0.x,p12.y),0)*b+
               history.SampleLevel(p12,0)*c+history.SampleLevel(float2(p3.x,p12.y),0)*d+history.SampleLevel(float2(p12.x,p3.y),0)*e;
    return sum/(a+b+c+d+e);
}

struct Resolved { float4 sky:SV_Target0; float2 range:SV_Target1; };
[shader("fragment")]
Resolved resolveMain(float4 position:SV_Position)
{
    Resolved o;
    float3 view=normalize(rayThrough(position.xy));
    // This pixel among the marched rays.
    float2 at=position.xy*cloud.size.zw/cloud.size.xy-cloud.phase.xy;
    int2 middle=int2(floor(at));
    float4 broad=0,fine=0,mean=0,square=0;
    float broadSum=0,fineSum=0,count=0;
    float2 range=0;
    const bool reuse=cloud.drift.z<.5;
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
        int2 cell=clamp(middle+int2(x,y),int2(0),int2(cloud.size.zw)-1);
        float4 c=marched.Load(int3(cell,0));
        if(c.a<0)continue;
        float2 away=float2(cell)+.5-at;
        float d=dot(away,away);
        float wide=exp(-d);
        broad+=wide*c;broadSum+=wide;
        count+=1;
        if(reuse){
            float narrow=exp(-8.*d);
            fine+=narrow*c;fineSum+=narrow;
            mean+=c;square+=c*c;
        }
        range+=wide*(1.02-c.a)*float2(marchedRange.Load(int3(cell,0)).x,1);
    }
    if(count==0||broadSum<1e-5){
        // Hidden, or below the horizon. The hemisphere stands in until it shows.
        o.sky=atmosphereMap.SampleLevel(hemisphereUV(view),0);
        o.range=0;
        return o;
    }
    broad/=broadSum;
    range.x/=range.y;
    // A reset has zero history weight. The full filter reduces exactly
    // to the broad estimate with unit weight. Retain its range for reprojection.
    if(!reuse){
        o.sky=float4(broad.rgb,saturate(broad.a));
        o.range=float2(range.x,min(1.,cloud.phase.w));
        return o;
    }
    float kept=0;
    float4 last=0;
    {
        // Where the cloud that shows here was on the last screen.
        float3 then=lighting.observer.xyz+view*(range.x*1000.);
        then.xz-=cloud.drift.xy;
        float4 clip=mul(lighting.previousViewProjection,float4(then,1));
        float2 uv=clip.xy/clip.w*.5+.5;
        if(clip.w>0&&all(uv>0)&&all(uv<1)){
            kept=historyWeight.SampleLevel(uv,0).y;
            if(kept>0){
                last=sharpHistory(uv);
                // Keep it near what this frame saw round the pixel.
                mean/=count;
                float4 spread=2.*sqrt(max(square/count-mean*mean,0))+.004;
                last=clamp(last,mean-spread,mean+spread);
            }
        }
    }
    // A pixel without much history takes the smooth estimate. Later ones count
    // by how close to the pixel a ray went, which brings out full size detail.
    float settled=saturate(kept*.4);
    float weight=lerp(1.,min(fineSum,1.),settled);
    float4 fresh=lerp(broad,fine/max(fineSum,1e-5),settled*saturate(fineSum*20.));
    o.sky=(last*kept+fresh*weight)/(kept+weight);
    o.sky.a=saturate(o.sky.a);
    o.range=float2(range.x,min(kept+weight,cloud.phase.w));
    return o;
}
