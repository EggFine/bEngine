#include "Material.slang"
#include "Environment.slang"

struct SkyVertex {float4 clip:SV_Position; float2 xy:TEXCOORD0;};
[shader("vertex")]
SkyVertex vertexMain(uint id:SV_VulkanVertexID){
    SkyVertex o;
    o.clip=float4(id==1?3.:-1.,id==2?3.:-1.,0,1);
    if(id>=3u){
        // 32 x 2 pixel strips. Adjacent columns update different rows so
        // a single phase does not form a long moving horizontal boundary.
        const uint width=1152u;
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

// The radial term prevents a horizontal ray from marching infinitely through
// a flat slab. Heights are relative to the scene's zero elevation.
static const float earthRadius=6371000.;
float shell(float mu,float h){
    float b=mu*earthRadius;
    return (2.*earthRadius*h)/max(1.,sqrt(b*b+2.*earthRadius*h)+b);
}

// All layers are world anchored. Integral wind offset, shear and erosion
// speeds are periodic when the simulation wraps at 65,536 metres.
float4 field(float3 uv){
    return cloudField.SampleLevel(uv,0.);
}
float cloudHeight(float3 p){
    return (p.y-lighting.cloudLayer.x)/(lighting.cloudLayer.y-lighting.cloudLayer.x);
}
float phaseHG(float cosine,float g){
    float d=max(.001,1.+g*g-2.*g*cosine);
    return (1.-g*g)/(12.56637*d*sqrt(d));
}

float densityAt(float3 p,bool detail,float span){
    float h=cloudHeight(p);
    if(h<=.0||h>=1.)return 0.;
    float cover=lighting.climate.x;
    float storm=smoothstep(.71,.98,cover);
    float3 q=p;
    q.xz-=lighting.flow.xy;
    q*=lighting.cloudLayer.z;
    q.xz+=lighting.flow.zw*(h*h*21.);
    q.y=558.+(h-.36)*980.;
    // Slowly varying coverage groups the cells into banks with clear air
    // in between. Convection pulls dense cells higher than isolated wisps.
    float4 front=field(q*float3(1.,.36,1.)/8192.+float3(.37,.22,.47));
    float3 warp=float3(front.b-.5,front.a-.5,front.g-.5);
    float3 s=(q+warp*154.)/4096.+float3(.76,.44,.19);
    float4 cells=field(s);
    float mass=front.r*.34+cells.r*.17+cells.g*.35+front.b*.14;
    float top=lerp(.47,.98,smoothstep(.29,.69,front.r+.14*(cells.g-.5)));
    float base=.07+(front.g-.5)*.12+(cells.a-.5)*.039;
    float column=smoothstep(base-.055,base+.083,h)*(1.-smoothstep(top*.62,top,h));
    float edge=mass-(.676-.305*cover-.006*storm);
    edge+=(.172*(cells.b-.48)+.077*(cells.a-.47))*(1.-.45*storm);
    edge-=.29*(1.-column);
    if(edge<-.072&&storm<.01)return 0.;
    if(detail){
        float3 drift=float3(lighting.flow.x,.5*lighting.flow.x,lighting.flow.y);
        float4 fold=field(q/1024.+warp*.24-drift/16384.);
        float erosion=.50*fold.g+.29*fold.b+.21*fold.a;
        edge+=.184*(erosion-.51)+.086*(fold.r-.5);
        if(abs(edge)<.12&&span<190.){
            float4 fine=field(q/256.+fold.gbr*.31-drift/4096.);
            edge+=.105*(dot(fine.gba,float3(.57,.29,.14))-.51)*(1.-smoothstep(45.,190.,span));
        }
    }
    // Stratiform cloud fills the spaces below the storm towers without
    // replacing the lower boundary by a perfectly level, opaque slab.
    float deck=storm*smoothstep(.12,.54,h)*(1.-smoothstep(.62,.92,h));
    float density=max(smoothstep(-.014,.102,edge)*column,deck*(.28+.6*cells.r));
    return density*lighting.climate.y;
}

float opticalDepth(float3 p,float3 L){
    float tau=0.;
    // A widening cone of samples sees both rim detail and neighbouring cells.
    tau+=densityAt(p+L*31.,true,30.)*67.;
    tau+=densityAt(p+L*109.+float3(7,0,-11),true,82.)*116.;
    tau+=densityAt(p+L*265.+float3(-22,5,13),false,170.)*209.;
    tau+=densityAt(p+L*556.+float3(32,-14,25),false,310.)*385.;
    tau+=densityAt(p+L*1080.,false,545.)*575.;
    return .018*tau;
}

// Thin ice layer above the liquid cloud deck. The anisotropy follows the
// upper-level wind. This layer can be seen through gaps in the cumulus.
float cirrus(float3 origin,float3 ray){
    float2 p=(origin.xz+ray.xz*shell(ray.y,5540.)-lighting.flow.xy*1.5)/16384.;
    float2 f=float2(.8*p.x+.6*p.y,-.6*p.x+.8*p.y);
    float4 macro=field(float3(f.x,.73,f.y));
    f.y+=.046*(macro.r-.5);
    float4 streaks=field(float3(f.x*1.75,.57,f.y*3.5));
    float veil=smoothstep(.46,.75,.54*macro.r+.34*streaks.r+.12*streaks.b);
    return veil*smoothstep(.03,.42,ray.y)*(.17+.13*streaks.g);
}

[shader("fragment")]
float4 fragmentMain(SkyVertex input):SV_Target{
    float2 q=input.xy/.994;
    float r2=dot(q,q);
    if(r2>1.027)return float4(0,0,0,1);
    float3 view=normalize(float3(q.x*sqrt(2.-r2),max(0.,1.-r2),q.y*sqrt(2.-r2)));
    float3 origin=lighting.observer.xyz;
    origin.xz+=float2(520.,-540.);
    float3 L=lighting.sun.xyz;
    float mu=dot(view,L);
    float day=lighting.radianceDay.w,warm=lighting.sky.x;
    float cover=lighting.climate.x;
    float storm=smoothstep(.71,.98,cover);
    float3 sky=clearAtmosphere(view);
    float golden=warm*smoothstep(.1,1.,day);
    float3 amber=lerp(float3(.08,.145,.272),float3(.99,.339,.085),pow(1.-view.y,2.66));
    sky=lerp(sky,amber+.27*float3(1.,.39,.12)*pow(saturate(mu),14),golden);
    float low=max(0.,lighting.cloudLayer.x-origin.y);
    float high=lighting.cloudLayer.y-origin.y;
    if(high<=0||cover<=.001||lighting.climate.y<=.001)return float4(sky,1);
    float veil=cirrus(origin,view)*smoothstep(.0,.23,cover);
    float3 sunTint=lerp(float3(1.,.909,.77),float3(1.33,.486,.136),warm);
    float3 cirrusTint=lighting.skyTint.rgb*lerp(float3(.74,.82,.95),sunTint*1.6,saturate(mu*.5+.5));
    sky=lerp(sky,cirrusTint*day,veil);
    float begin=shell(view.y,low);
    float end=shell(view.y,high);
    float align=saturate(mu);
    // A small, view-independent sample offset breaks up regular shell bands
    // without injecting a different noise pattern on each frame.
    float offset=frac(52.982f*frac(dot(floor(input.clip.xy),float2(.06711056,.00583715))))-.5;
    float forward=.63*phaseHG(mu,.68)+.25*phaseHG(mu,.31)+.12*phaseHG(mu,-.23);
    float3 solar=sunTint*(1.-.64*storm)*(.56+day*.44)*smoothstep(-.008,.13,lighting.sunBody.y);
    float3 moonlight=float3(.026,.039,.067)*smoothstep(.0,.16,lighting.moonBody.y);
    float3 baseAmbient=lerp(float3(.044,.067,.106),float3(.060,.078,.098),storm);
    float3 topAmbient=lerp(float3(.235,.318,.424),float3(.19,.248,.286),storm);
    float3 indirectTint=lerp(float3(1),float3(1.08,.65,.51),warm);
    const int steps=54;
    float ds=(end-begin)/float(steps);
    float tr=1.;
    float3 scatter=0;
    [loop]for(int i=0;i<steps;++i){
        float t=begin+(float(i)+.5+offset*.48*smoothstep(24.,170.,ds))*ds;
        float3 p=origin+view*t;
        p.y+=t*t/(2.*earthRadius);
        float den=densityAt(p,true,ds);
        if(den<.001)continue;
        float h=saturate(cloudHeight(p));
        float extinction=1.-exp(-den*ds*.0165);
        float tau=opticalDepth(p,L);
        float direct=exp(-tau);
        float powder=1.-exp(-den*6.);
        float multiple=.34*exp(-.27*tau)+.093*exp(-.047*tau);
        float illumination=(.58+forward*1.33)*direct+(.29+.69*forward)*multiple;
        illumination*=lerp(.68+.39*powder,1.07,smoothstep(.31,.99,mu));
        float3 ambient=lerp(baseAmbient,topAmbient,smoothstep(.04,.94,h));
        ambient*=indirectTint*(.61+.39*day)*(1.-.36*den)*lighting.skyTint.rgb;
        float3 light=ambient*day*(1.+.46*storm)+(solar+moonlight)*illumination+float3(.002,.004,.012)*(1.-day);
        scatter+=tr*extinction*light;
        tr*=1.-extinction;
        if(tr<.004)break;
    }
    if(storm>.02){
        float shadow=0.;
        [unroll]for(int j=0;j<7;++j){
            float3 p=origin+view*(begin*(.51+.079*float(j)));
            p.xz-=lighting.flow.xy*1.5;
            float4 a=field(p/2048.);
            float4 b=field(p/512.);
            float v=a.r*.53+a.g*.25+b.r*.15+b.g*.07;
            shadow+=smoothstep(.446,.659,v);
        }
        float scud=1.-exp(-.31*shadow);
        scatter=lerp(scatter,float3(.027,.039,.062)*day,scud*storm);
    }
    // Integrate light passing through breaks in the cloud bank in the air
    // between the eye and the deck. March a short distance toward the sun.
    float shafts=0.;
    if(mu>.25&&day>.001&&storm<.98){
        [unroll]for(int k=0;k<8;++k){
            float3 below=origin+view*(min(7500.,begin)*(.0625+.125*k));
            float t=(lighting.cloudLayer.x-below.y)/max(.1,L.y);
            float dh=(lighting.cloudLayer.y-lighting.cloudLayer.x)/max(.1,L.y);
            float shade=densityAt(below+L*(t+.23*dh),false,320.)+densityAt(below+L*(t+.46*dh),false,320.);
            shafts+=exp(-shade*6.)*.125;
        }
    }
    float horizon=1.-exp(-(.000027+.000116*storm)*begin);
    float3 haze=lighting.hazeTint.rgb*lerp(float3(.578,.69,.82),float3(.203,.273,.339),storm)*day;
    haze=lerp(haze,sunTint*.74,day*warm*.61);
    scatter=lerp(scatter,haze*(1.-tr),horizon);
    float shaftWeight=smoothstep(.25,.79,align)*(1.-smoothstep(.12,.91,view.y))*(1.-storm);
    float3 c=(scatter+tr*sky)*(1.-.21*shaftWeight*(1.-shafts));
    c+=solar*shafts*shaftWeight*(.046+.27*pow(align,7))*(.78+.57*warm);
    return float4(max(0.,c),saturate(tr*(1.-.53*veil)));
}
