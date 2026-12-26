// Include after Material.slang. Scene-linear values, metres, Y up.
[[vk::binding(5,2)]] Sampler3D cloudField;
[[vk::binding(6,2)]] Sampler2D atmosphereMap;
[[vk::binding(7,2)]] Sampler3D indirectGrid;
[[vk::binding(8,2)]] Sampler2D cloudView; // The sky as the camera sees it, where lighting.skyTint.w is set.

bool environmentEnabled(){return lighting.air.y>.5;}

float3 clearAtmosphere(float3 d){
    float h=saturate(d.y);
    float horizon=pow(1.-h,lerp(4.45,3.35,smoothstep(.42,.94,lighting.climate.x)));
    float warm=lighting.sky.x;
    float overcast=smoothstep(.49,1.,lighting.climate.x);
    float3 zenith=lerp(float3(.025,.129,.343),float3(.182,.237,.302),overcast);
    float3 rim=lerp(float3(.765,.936,1.09),float3(.494,.557,.615),overcast);
    float3 color=lerp(zenith,rim,horizon);
    // Blue scattered light survives above the low, nearly white aerosol layer.
    color+=float3(.005,.041,.101)*4.*h*(1.-h)*(1.-overcast);
    float cosine=saturate(dot(d,lighting.sunBody.xyz));
    color+=float3(.88,.69,.46)*(pow(cosine,7)*.16+pow(cosine,49)*.58)*(1.-.7*overcast);
    color=lerp(color,float3(1.23,.462,.144)*(horizon+.18),warm*.67);
    return lighting.skyTint.rgb*lerp(float3(.005,.011,.031),color,lighting.radianceDay.w);
}

float2 hemisphereUV(float3 d){
    // Lambert equal-area hemisphere. Inverse mapping is in Clouds.slang.
    return .5+.497*d.xz*rsqrt(1.+saturate(d.y));
}
// The sky without clouds, in the colours of a low sun.
float3 openSky(float3 d){
    float golden=lighting.sky.x*smoothstep(.1,1.,lighting.radianceDay.w);
    float facing=smoothstep(-.7,.97,dot(d,lighting.sunBody.xyz));
    float h=saturate(d.y);
    float3 rim=lerp(float3(.51,.364,.358),float3(1.12,.396,.104),facing);
    float3 amber=lerp(float3(.038,.106,.245),rim,pow(1.-h,lerp(4.9,3.48,facing)));
    amber+=.34*float3(1.,.39,.12)*pow(saturate(dot(d,lighting.sun.xyz)),14);
    amber+=float3(.062,.016,.035)*(1.-facing)*exp(-95.*(h-.146)*(h-.146));
    return lerp(clearAtmosphere(d),amber,golden);
}
float3 skyIrradiance(){
    float storm=lighting.climate.z;
    float cloud=smoothstep(.5,1.,lighting.climate.x);
    float3 light=lerp(float3(.344,.482,.668),float3(.494,.56,.612),cloud);
    // A deep, rain-bearing cloud deck diffuses light even after the
    // direct beam has gone. Preserve the cooler horizon in wet shadows.
    float deck=cloud*smoothstep(.73,1.58,lighting.climate.y);
    light=lerp(light,float3(.418,.491,.571),deck*.77);
    light*=1.-.42*storm;
    // Even under a golden horizon the zenith still illuminates shadows
    // with cooler light. Irradiance falls before the solar disc sets.
    float altitude=smoothstep(-.025,.45,lighting.sunBody.y);
    light*=lerp(.37,1.,altitude)*lerp(float3(1),float3(1.12,.88,.81),lighting.sky.x*(1.-.58*cloud));
    float3 night=float3(.028,.043,.074)*(1.-.58*storm);
    return lighting.skyTint.rgb*lerp(night,light,lighting.radianceDay.w);
}
// What distance fades to, looking along a direction. The low sky fades to it
// too, so the land, the haze and the sky meet without an edge. `share` is how
// much of the view the haze takes: a thin veil over something near is grey, and
// only a long way through it takes on the colour of the low sky.
float3 hazeLight(float3 viewDir,float share){
    float facing=pow(saturate(dot(viewDir,lighting.sun.xyz)),5);
    float3 air=lighting.hazeTint.rgb*lerp(float3(.023,.038,.075),float3(.476,.605,.74),lighting.radianceDay.w);
    float storm=smoothstep(.68,.98,lighting.climate.x);
    air*=1.-.74*storm;
    // A low sun warms the side it stands on and leaves the other a cool grey.
    float2 sun=lighting.sunBody.xz,view=viewDir.xz;
    float toward=smoothstep(-.9,1.,dot(sun,view)*rsqrt(max(dot(sun,sun)*dot(view,view),1e-6)));
    air*=lerp(float3(1),lerp(float3(.79,.585,.515),float3(.95,.54,.42),toward),lighting.sky.x);
    float3 low=openSky(normalize(float3(viewDir.x,.06,viewDir.z)));
    air=lerp(air,low,.4*share*(1.-smoothstep(.4,.9,lighting.climate.x))*lerp(1.,toward,lighting.sky.x));
    return air+lighting.radianceDay.rgb*.082*facing*(1.-.94*storm);
}
float3 hazeLight(float3 viewDir){return hazeLight(viewDir,1.);}
// The mean of exp(-h/scale) between two heights.
float thinning(float a,float b,float scale){
    float x=(b-a)/scale;
    return abs(x)<.001?exp(-a/scale):(exp(-a/scale)-exp(-b/scale))/x;
}
// How much haze lies between the eye and a height, over a distance. Most of
// it lies low above hazeBase and fills hollows. A thin share reaches high, so
// hills pale one behind another.
float hazeDepth(float height,float distance){
    float a=max(0.,lighting.observer.y-lighting.hazeTint.w),b=max(0.,height-lighting.hazeTint.w);
    return lighting.air.x*max(0.,distance-3.)*(.82*thinning(a,b,45.)+.18*thinning(a,b,900.));
}
// Past the edge of the land a plain goes on, seen through the same haze, so
// that the edge does not show.
float3 distantPlain(float3 d){
    float height=lighting.observer.y-lighting.hazeTint.w;
    float reach=clamp(height/max(-d.y,1e-4),4000.,60000.);
    float3 plain=float3(.145,.15,.12)*(skyIrradiance()+.25*lighting.radianceDay.rgb*(1.-.9*smoothstep(.71,.98,lighting.climate.x)));
    // Level at the horizon, as the sky above it is, or a line would show there.
    float below=d.y/.035;
    float clear=exp(-hazeDepth(lighting.hazeTint.w,reach))*(1.-exp(-below*below));
    return lerp(hazeLight(d,1.-clear),plain,clear);
}
// Puts the sun, the moon and what lies below the horizon into a sky sample.
float3 completeSky(float3 d,float4 result){
    float storm=smoothstep(.71,.98,lighting.climate.x);
    float3 air=hazeLight(d);
    // Haze gathers toward the horizon.
    float above=d.y/lerp(.05,.1,storm);
    result=lerp(result,float4(air,0),exp(-above*above));
    if(d.y<0.)result=float4(distantPlain(d),0);
    float3 sun=lighting.sunBody.xyz,moon=lighting.moonBody.xyz;
    float mu=saturate(dot(d,sun));
    float glow=(.57*pow(mu,256.)+9.*smoothstep(.999927,.999981,mu))*smoothstep(-.009,.014,sun.y);
    float moonCos=saturate(dot(d,moon));
    float3 right=normalize(cross(float3(0,1,0),moon));
    float2 disc=float2(dot(right,d),dot(cross(moon,right),d))/.0102;
    float halo=pow(moonCos,480.)*.047+pow(moonCos,3700.)*.112;
    float maria=cloudField.SampleLevel(float3(.44+disc*.21,.87),0).r;
    float lunar=(halo+(1.-smoothstep(.89,1.08,length(disc)))*(.69+.5*maria)*step(.99,moonCos))*
        smoothstep(-.008,.032,moon.y);
    float3 sunlight=lerp(float3(4.25,3.82,3.35),float3(5.22,2.04,.62),lighting.sky.x);
    float trans=result.a*(1.-smoothstep(.76,.98,lighting.climate.x))*smoothstep(-.005,.01,d.y);
    return result.rgb+(sunlight*glow+float3(.72,.84,1.04)*lunar)*trans;
}
// The sky in any direction, for reflections.
float3 weatherSky(float3 d){
    float4 result=float4(openSky(d),1.);
    if(lighting.cloudLayer.w>.5)
        result=atmosphereMap.SampleLevel(hemisphereUV(d),0);
    return completeSky(d,result);
}
// The sky behind the scene, for the pixel that looks along d.
float3 weatherBackdrop(float3 d){
    if(lighting.skyTint.w<.5)return weatherSky(d);
    float4 clip=mul(lighting.captureProjection,float4(d,0));
    // The capture projection shows a margin round the view: 1/0.88 of it.
    return completeSky(d,cloudView.SampleLevel(clip.xy/(clip.w*1.76)+.5,0));
}
float cloudVisibility(float3 p){
    if(!environmentEnabled())return 1.;
    // The dry cloud model retains a small direct component. When rain
    // fills the gap below a closed deck, only diffuse skylight remains.
    float beam=1.-smoothstep(.76,.97,lighting.climate.x)*smoothstep(.12,.64,lighting.climate.z);
    if(beam<=0.)return 0.;
    if(lighting.cloudLayer.w<.5)return beam*(1.-.76*smoothstep(.42,1.,lighting.climate.x));
    float altitude=max(10.,lerp(lighting.cloudLayer.x,lighting.cloudLayer.y,.38)-lighting.observer.y);
    float3 projected=normalize(lighting.sun.xyz+(p-lighting.observer.xyz)*(lighting.sun.y/altitude));
    // Offset the solar ray at the layer's mean altitude to project moving
    // shadows onto receivers instead of darkening the whole scene uniformly.
    float2 uv=hemisphereUV(projected);
    float a=atmosphereMap.SampleLevel(uv,0).a;
    return beam*lerp(.038,1.,smoothstep(.02,.96,a));
}
float3 weatherSun(float3 p){
    return lighting.radianceDay.rgb*cloudVisibility(p);
}
// Direct sky visibility, diffuse sky bounce and diffuse solar bounce are
// independent. Weather can relight a static region without rebuilding probes.
float3 diffuseEnvironment(float3 p,float3 n,float3 sunAtReceiver){
    float3 sky=skyIrradiance();
    float up=saturate(.5+.5*n.y);
    // Use separate upper and lower hemispheres. A wall catches diffuse
    // skylight and some sunlight returned by the street. Ceilings do not
    // face the open sky. Baked areas already include their own bounce.
    float3 ground=sky*lerp(float3(.18,.155,.125),float3(.119,.117,.115),lighting.surfaceWater.w);
    if(lighting.gridSize.w<.5)
        ground+=sunAtReceiver*max(0.,lighting.sun.y)*float3(.044,.036,.028);
    float3 hemi=lerp(ground,sky,up);
    if(lighting.gridSize.w<.5)return hemi;
    float3 grid=(p-lighting.gridMin.xyz)/lighting.gridMin.w+n*.34;
    float3 inside=min(grid,lighting.gridSize.xyz-1.-grid);
    float edge=smoothstep(-1.,.48,min(min(inside.x,inside.z),inside.y));
    float3 uv=(clamp(grid,0.,lighting.gridSize.xyz-1.)+.5)/lighting.gridSize.xyz;
    uv.y/=3.;
    float4 skyProbe=indirectGrid.SampleLevel(uv,0.);
    float3 sunProbe=indirectGrid.SampleLevel(uv+float3(0,1./3.,0),0.).rgb;
    float3 localProbe=indirectGrid.SampleLevel(uv+float3(0,2./3.,0),0.).rgb;
    float3 skyBounce=skyProbe.rgb*skyProbe.rgb*sky;
    float3 sunBounce=sunProbe*sunProbe*sunAtReceiver*(lighting.air.w/3.14159265);
    float3 indirect=(skyBounce+sunBounce+localProbe*localProbe)*lighting.air.z*(1.34-.52*n.y);
    float3 visibleSky=hemi*lerp(.116,1.,skyProbe.a);
    return lerp(hemi,visibleSky+indirect,edge);
}

float3 weatherFog(float3 c,float3 p,float3 viewDir,float distance){
    float h=max(0.,.5*(p.y+lighting.observer.y)-lighting.hazeTint.w);
    // Keep contrast in the first street, with a low, denser layer over
    // distant ground. Preserve the far horizon and storm visibility.
    float depth=hazeDepth(p.y,distance);
    float low=exp(-h*.048);
    float clear=1.-smoothstep(.4,.92,lighting.climate.x);
    float middle=smoothstep(42.,225.,distance)*(1.-smoothstep(320.,1150.,distance));
    depth*=1.+clear*((.28*low-.11)*middle-.21*(1.-smoothstep(10.,95.,distance)));
    // A shallow humid layer collects between roof lines. Integrate over
    // the eye-to-surface segment so hills emerge above the layer, and the
    // visible depth changes continuously when walking up to a rooftop.
    float day=lighting.radianceDay.w;
    float golden=lighting.sky.x*day;
    float2 heights=max(0.,float2(lighting.observer.y,p.y)-lighting.hazeTint.w);
    float humid=thinning(heights.x,heights.y,23.);
    float beyond=max(0.,distance-34.);
    float bank=(1.-exp(-beyond*.00165))*smoothstep(0.,112.,beyond);
    float airMass=clear*bank*(.24+humid*(1.08+.63*golden+.27*lighting.climate.w));
    depth+=airMass*lerp(.19,1.,day);
    float haze=1.-exp(-depth);
    float3 air=hazeLight(viewDir,haze);
    float toward=smoothstep(-.14,.97,dot(lighting.sunBody.xyz,viewDir));
    float3 tint=lerp(float3(.73,.926,1.075),float3(1.05,1.,.94),toward);
    tint=lerp(tint,lerp(float3(.70,.91,1.25),float3(1.09,.954,.79),toward),golden);
    air*=lerp(float3(1),tint,clear*day*smoothstep(18.,178.,distance)*(1.-haze*haze));
    // Short wavelengths scatter out of the line of sight more readily.
    // At the horizon all channels must still converge to the same sky.
    float chroma=haze*(1.-haze)*clear*day;
    c=lerp(c,dot(c,float3(.2126,.7152,.0722)).xxx,.58*chroma);
    c*=1.+float3(.14,.021,-.15)*chroma;
    // Wind-sheared curtains of spray appear between the camera and the
    // object. Keep these in world space so they do not follow the screen.
    float rain=lighting.climate.z;
    // After a shower, patches of mist linger over wet low ground. Keep
    // nearby rooms clear and fade the effect as the ground dries.
    float residual=lighting.climate.w*(1.-smoothstep(.03,.42,rain));
    residual*=smoothstep(12.,48.,distance)*exp(-h*.16);
    if(rain>.015 || residual>.005){
        float3 mid=lerp(lighting.observer.xyz,p,.63);
        mid.xz-=lighting.flow.xy*.25;
        mid.xz-=lighting.flow.zw*mid.y*.12;
        float2 mist=cloudField.SampleLevel(mid*float3(.015625,.00390625,.015625),0).rg;
        float patch=smoothstep(.26,.75,mist.r*.70+mist.g*.30);
        float aerosol=rain*(.0028+.012*patch)*exp(-h*.085);
        aerosol+=.0024*residual*residual*(.15+.85*patch);
        haze=1.-(1.-haze)*exp(-aerosol*max(0.,distance-3.5));
        air+=lighting.hazeTint.rgb*rain*patch*float3(.026,.032,.034);
    }
    return lerp(c,air,haze);
}
