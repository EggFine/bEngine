// Include after Material.slang. Scene-linear values, metres, Y up.
[[vk::binding(5,2)]] Sampler3D cloudField;
[[vk::binding(6,2)]] Sampler2D atmosphereMap;
[[vk::binding(7,2)]] Sampler3D indirectGrid;
[[vk::binding(8,2)]] Sampler2D cloudView; // The sky as the camera sees it, where lighting.skyTint.w is set.

bool environmentEnabled(){return lighting.air.y>.5;}

float3 clearAtmosphere(float3 d){
    float h=saturate(d.y);
    float horizon=pow(1.-h,3.4);
    float warm=lighting.sky.x;
    float overcast=smoothstep(.49,1.,lighting.climate.x);
    float3 zenith=lerp(float3(.042,.161,.357),float3(.182,.237,.302),overcast);
    float3 rim=lerp(float3(.802,.94,1.066),float3(.494,.557,.615),overcast);
    float3 color=lerp(zenith,rim,horizon);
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
    float3 amber=lerp(float3(.08,.145,.272),float3(.99,.339,.085),pow(1.-saturate(d.y),2.66));
    amber+=.27*float3(1.,.39,.12)*pow(saturate(dot(d,lighting.sun.xyz)),14);
    return lerp(clearAtmosphere(d),amber,golden);
}
float3 skyIrradiance(){
    float storm=lighting.climate.z;
    float cloud=smoothstep(.5,1.,lighting.climate.x);
    float3 light=lerp(float3(.363,.509,.696),float3(.504,.566,.604),cloud);
    light*=1.-.54*storm;
    light*=lerp(float3(1),float3(1.06,.74,.58),lighting.sky.x);
    return lighting.skyTint.rgb*lerp(float3(.015,.024,.05),light,lighting.radianceDay.w);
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
    if(lighting.cloudLayer.w<.5)return 1.-.76*smoothstep(.42,1.,lighting.climate.x);
    float altitude=max(10.,lerp(lighting.cloudLayer.x,lighting.cloudLayer.y,.38)-lighting.observer.y);
    float3 projected=normalize(lighting.sun.xyz+(p-lighting.observer.xyz)*(lighting.sun.y/altitude));
    // Offset the solar ray at the layer's mean altitude to project moving
    // shadows onto receivers instead of darkening the whole scene uniformly.
    float2 uv=hemisphereUV(projected);
    float a=atmosphereMap.SampleLevel(uv,0).a;
    return lerp(.038,1.,smoothstep(.02,.96,a));
}
float3 weatherSun(float3 p){
    return lighting.radianceDay.rgb*cloudVisibility(p);
}
// Direct sky visibility, diffuse sky bounce and diffuse solar bounce are
// independent. Weather can relight a static region without rebuilding probes.
float3 diffuseEnvironment(float3 p,float3 n,float3 sunAtReceiver){
    float3 sky=skyIrradiance();
    float3 hemi=sky*lerp(float3(.185,.156,.122),float3(1),saturate(.52+.52*n.y));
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
    float haze=1.-exp(-hazeDepth(p.y,distance));
    float3 air=hazeLight(viewDir,haze);
    // Wind-sheared curtains of spray appear between the camera and the
    // object. Keep these in world space so they do not follow the screen.
    float rain=lighting.climate.z;
    if(rain>.015){
        float3 mid=lerp(lighting.observer.xyz,p,.63);
        mid.xz-=lighting.flow.xy*.25;
        mid.xz-=lighting.flow.zw*mid.y*.12;
        float2 mist=cloudField.SampleLevel(mid*float3(.015625,.00390625,.015625),0).rg;
        float patch=smoothstep(.26,.75,mist.r*.70+mist.g*.30);
        float aerosol=rain*(.0028+.012*patch)*exp(-h*.085);
        haze=1.-(1.-haze)*exp(-aerosol*max(0.,distance-3.5));
        air+=lighting.hazeTint.rgb*rain*patch*float3(.026,.032,.034);
    }
    return lerp(c,air,haze);
}
