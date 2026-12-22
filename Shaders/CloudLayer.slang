// The cloud layer: its density, its light, and the march that turns a view ray
// into sky. Include after Material.slang and Environment.slang.

// The radial term prevents a horizontal ray from marching infinitely through
// a flat slab. Heights are relative to the scene's zero elevation.
static const float earthRadius=6371000.;
float shell(float mu,float h){
    float b=mu*earthRadius;
    return (2.*earthRadius*h)/max(1.,sqrt(b*b+2.*earthRadius*h)+b);
}

// All layers are world anchored. Integral wind offset, shear and erosion
// speeds are periodic when the simulation wraps at 65,536 metres. `width` is
// how many metres one sample stands for, `tile` how many the volume spans.
float4 field(float3 uv,float tile,float width){
    return cloudField.SampleLevel(uv,log2(max(width*128./tile,1.)));
}
float4 field(float3 uv){
    return cloudField.SampleLevel(uv,0.);
}
// Turned and scaled by whole numbers of the wrap, so that two layers never
// repeat together within it and neither lines up with the axes.
float3 turned(float3 q,float2 turn,float rise){
    return float3((turn.x*q.x+turn.y*q.z)/65536.,q.y/rise,(turn.x*q.z-turn.y*q.x)/65536.);
}
float cloudHeight(float3 p){
    return (p.y-lighting.cloudLayer.x)/(lighting.cloudLayer.y-lighting.cloudLayer.x);
}
float phaseHG(float cosine,float g){
    float d=max(.001,1.+g*g-2.*g*cosine);
    return (1.-g*g)/(12.56637*d*sqrt(d));
}

// The large forms of the clouds at a point. Positive edges are inside, before
// detail moves them by up to CloudDetail either way.
static const float CloudDetail=.13;
struct CloudForm { float3 q; float h, edge, column, deck; float4 front; };
// `known`: the banks were read near here already and stand in o.front.
bool cloudForm(float3 p,float width,bool known,inout CloudForm o){
    o.h=cloudHeight(p);
    if(o.h<=.0||o.h>=1.)return false;
    float cover=lighting.climate.x;
    float storm=smoothstep(.71,.98,cover);
    float3 q=p;
    q.xz-=lighting.flow.xy;
    q*=lighting.cloudLayer.z;
    q.xz+=lighting.flow.zw*(o.h*o.h*21.);
    q.y=558.+(o.h-.36)*980.;
    // Slowly varying coverage groups the cells into banks with clear air
    // in between. Convection pulls dense cells higher than isolated wisps.
    if(!known)o.front=field(turned(q,float2(7,3),22755.)+float3(.37,.22,.47),8600.,width);
    float4 front=o.front;
    float4 cells=field(turned(q+(front.bag-.5)*154.,float2(15,-4),4096.)+float3(.76,.44,.19),4220.,width);
    float mass=front.r*.34+cells.r*.17+cells.g*.35+front.b*.14;
    float top=lerp(.47,.98,smoothstep(.29,.69,front.r+.14*(cells.g-.5)));
    float base=.06+(front.g-.5)*.10+(cells.a-.5)*.03;
    o.column=smoothstep(base-.03,base+.05,o.h)*(1.-smoothstep(top*.62,top,o.h));
    o.edge=mass-(.676-.305*cover-.006*storm)+.172*(cells.b-.48)*(1.-.45*storm)-.29*(1.-o.column);
    // Stratiform cloud fills the spaces below the storm towers without
    // replacing the lower boundary by a perfectly level, opaque slab.
    o.deck=storm*smoothstep(.12,.54,o.h)*(1.-smoothstep(.62,.92,o.h))*(.28+.6*cells.r);
    o.q=q;
    return o.edge>-CloudDetail||o.deck>.001;
}
float densityOf(CloudForm c,float edge,float sharp){
    return max(smoothstep(.036-sharp,.036+sharp,edge)*smoothstep(0.,.35,c.column),c.deck)*lighting.climate.y;
}
// Rounded lumps on the large forms, smaller lumps on those, turning into
// wisps under the base. What a pixel cannot hold averages out in the mips.
float densityAt(CloudForm c,float width){
    float edge=c.edge;
    if(edge>-CloudDetail&&edge<.2){
        float3 drift=float3(lighting.flow.x,.5*lighting.flow.x,lighting.flow.y);
        float billow=smoothstep(.05,.3,c.h);
        float4 fold=field(c.q/1024.+(c.front.bag-.5)*.24-drift/16384.,1024.,width);
        float lump=.55*fold.g+.28*fold.b+.17*fold.a-.5;
        edge+=.24*lump*lerp(.55,1.,billow)+.06*(fold.r-.5);
        if(abs(edge)<.1&&width<40.){
            float4 fine=field(c.q/256.+fold.gbr*.2-drift/4096.,256.,width);
            edge+=.115*(dot(fine.gba,float3(.52,.3,.18))-.5)*lerp(.6,1.,billow);
        }
    }
    return densityOf(c,edge,.026);
}
float densityAt(float3 p,float width,bool known,inout CloudForm c){
    return cloudForm(p,width,known,c)?densityOf(c,c.edge,.05):0.;
}

// What stands between a point in a cloud and the sun. `c` is the form there.
float opticalDepth(float3 p,float3 L,float width,CloudForm c){
    // A widening cone of samples sees both rim detail and neighbouring cells.
    float tau=0.;
    if(cloudForm(p+L*24.,max(width,6.),true,c))tau+=(width<30.?densityAt(c,max(width,6.)):densityOf(c,c.edge,.05))*52.;
    tau+=densityAt(p+L*92.+float3(7,0,-11),max(width,24.),true,c)*102.;
    tau+=densityAt(p+L*265.+float3(-22,5,13),60.,true,c)*224.;
    tau+=densityAt(p+L*556.+float3(32,-14,25),120.,false,c)*385.;
    tau+=densityAt(p+L*1080.,240.,true,c)*575.;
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

// The sky along a view ray above the horizon: colour, and what the clouds let
// through of the sun and the moon. `offset`, 0 to 1, places the samples within
// their steps, and `stride` stretches those. `range` is the distance of the cloud that shows, for telling
// where it was in an earlier frame. `spread` is the width of a pixel at one metre.
float4 marchSky(float3 view,float offset,float spread,float stride,out float range){
    range=60000.;
    float3 origin=lighting.observer.xyz;
    origin.xz+=float2(520.,-540.);
    float3 L=lighting.sun.xyz;
    float mu=dot(view,L);
    float day=lighting.radianceDay.w,warm=lighting.sky.x;
    float cover=lighting.climate.x;
    float storm=smoothstep(.71,.98,cover);
    float3 sky=openSky(view);
    // Clouds too far to march close the low sky as they gather.
    sky=lerp(sky,hazeLight(view),smoothstep(.2,.6,cover)*(1.-smoothstep(.01,.075,view.y)));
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
    float forward=.63*phaseHG(mu,.68)+.25*phaseHG(mu,.31)+.12*phaseHG(mu,-.23);
    float3 solar=sunTint*(1.-.64*storm)*(.56+day*.44)*smoothstep(-.008,.13,lighting.sunBody.y);
    float3 moonlight=float3(.026,.039,.067)*smoothstep(.0,.16,lighting.moonBody.y);
    float3 baseAmbient=lerp(float3(.044,.067,.106),float3(.060,.078,.098),storm);
    float3 topAmbient=lerp(float3(.235,.318,.424),float3(.19,.248,.286),storm);
    float3 indirectTint=lerp(float3(1),float3(1.08,.65,.51),warm);
    // Farther than this only the haze shows, or a closed deck.
    const float farthest=48000.;
    end=min(end,max(begin,farthest)+2000.);
    // Long strides look for cloud. Where one lands in it, short steps start
    // again from the stride before. Both grow with distance.
    float t=begin+offset*stride*max(80.,.044*begin);
    float tr=1.;
    float3 scatter=0;
    float2 seen=0.;
    int inside=0;
    int lit=0;
    float tau=0.;
    CloudForm form=(CloudForm)0;
    [loop]for(int i=0;i<112&&t<end;++i){
        float fine=stride*max(20.,.011*t);
        float3 p=origin+view*t;
        p.y+=t*t/(2.*earthRadius);
        float width=t*spread;
        bool near=cloudForm(p,inside>0?width:max(width,fine),false,form);
        if(inside==0){
            if(!near){t+=fine*4.;continue;}
            inside=4;
            t=max(t-fine*3.,begin+offset*fine);
            continue;
        }
        float den=near?densityAt(form,width):0.;
        den*=1.-(1.-storm)*smoothstep(.55*farthest,farthest,t);
        if(den<.001){--inside;t+=near&&form.edge>-.06?fine:2.*fine;continue;}
        inside=4;
        float h=form.h;
        float extinction=1.-exp(-den*fine*.0165);
        // Behind the lit rim the shade changes slowly: every other step will do.
        if(lit<2||(lit&1)==0)tau=opticalDepth(p,L,width,form);
        ++lit;
        float direct=exp(-tau);
        float powder=1.-exp(-den*6.);
        float multiple=.34*exp(-.27*tau)+.093*exp(-.047*tau);
        float illumination=(.58+forward*1.33)*direct+(.29+.69*forward)*multiple;
        illumination*=lerp(.68+.39*powder,1.07,smoothstep(.31,.99,mu));
        float3 ambient=lerp(baseAmbient,topAmbient,smoothstep(.04,.94,h));
        ambient*=indirectTint*(.61+.39*day)*(1.-.36*den)*lighting.skyTint.rgb;
        float3 light=ambient*day*(1.+.46*storm)+(solar+moonlight)*illumination+float3(.002,.004,.012)*(1.-day);
        scatter+=tr*extinction*light;
        seen+=tr*extinction*float2(t,1.);
        tr*=1.-extinction;
        if(tr<.02){tr=0.;break;}
        t+=fine;
    }
    if(seen.y>.001)range=seen.x/seen.y;
    else range=begin;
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
    float shaftWeight=smoothstep(.25,.79,align)*(1.-smoothstep(.12,.91,view.y))*(1.-storm);
    if(shaftWeight>.001&&day>.001){
        [unroll]for(int k=0;k<5;++k){
            float3 below=origin+view*(min(7500.,begin)*(.1+.2*k));
            float rise=(lerp(lighting.cloudLayer.x,lighting.cloudLayer.y,.35)-below.y)/max(.1,L.y);
            CloudForm c=(CloudForm)0;
            shafts+=exp(-densityAt(below+L*rise,120.,false,c)*12.)*.2;
        }
    }
    float horizon=1.-exp(-(.000027+.000116*storm)*range);
    scatter=lerp(scatter,hazeLight(view)*(1.-tr),horizon);
    float3 c=(scatter+tr*sky)*(1.-.21*shaftWeight*(1.-shafts));
    c+=solar*shafts*shaftWeight*(.046+.27*pow(align,7))*(.78+.57*warm);
    return float4(max(0.,c),saturate(tr*(1.-.53*veil)));
}
