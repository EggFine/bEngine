// Sunlight that one shadow map, `half` metres to each side of its middle, lets
// through to a surface. The offsets are in proportion to a texel, whatever the
// size of the scene, and the texels hold still on the ground.
float sunFilter(Sampler2DShadow map,float4x4 light,float half,float3 world,float3 normal){
    uint w,h;
    map.GetDimensions(w,h);
    float worldTexel=2.*half/float(w);
    float nl=dot(normal,lighting.sun.xyz);
    float3 offset=normal*sign(nl)*(.20+.57*(1.-saturate(abs(nl))))*worldTexel;
    float4 p=mul(light,float4(world+offset,1));
    float2 uv=p.xy*.5+.5;
    if(any(uv<0.)||any(uv>1.)||p.z<0.||p.z>1.)return 1.;
    float z=p.z-(.25+.29*(1.-saturate(abs(nl))))*worldTexel/(3.9*lighting.sun.w);
    // Three by three texels, weighted max(1.5-distance,0) along each axis. Two
    // blended samples an axis give the same sum: the outer texels' weights and
    // half of the middle one's each.
    float2 pos=uv*float(w)-.5;
    float2 center=floor(pos+.5);
    float2 shift=pos-center;
    float2 middle=.5*(1.5-abs(shift));
    float2 low=.5-shift+middle,high=.5+shift+middle;
    float2 a=(center-.5+middle/low)/float(w);
    float2 b=(center+.5+(.5+shift)/high)/float(w);
    float sum=low.x*low.y*map.SampleCmpLevelZero(a,z)
             +high.x*low.y*map.SampleCmpLevelZero(float2(b.x,a.y),z)
             +low.x*high.y*map.SampleCmpLevelZero(float2(a.x,b.y),z)
             +high.x*high.y*map.SampleCmpLevelZero(b,z);
    return sum/((low.x+high.x)*(low.y+high.y));
}

// One in the middle of a map, zero before its border.
float sunCover(float4x4 light,float3 world){
    float2 at=abs(mul(light,float4(world,1)).xy);
    return 1.-smoothstep(.76,.985,max(at.x,at.y));
}

// A point in the air has no receiving plane and needs neither a normal
// offset nor a surface filter. Keep both temporal maps during a cross-fade.
float airSample(Sampler2DShadow map,float4x4 light,float3 p){
    float3 q=mul(light,float4(p,1)).xyz;
    if(any(abs(q.xy)>1.)||q.z<=0.||q.z>=1.)return 1.;
    return map.SampleCmpLevelZero(.5+.5*q.xy,q.z);
}
float sunInAir(float3 p){
    if(lighting.cascades.x<=0.){
        float light=airSample(sunMaps[5],lighting.lightMatrix,p);
        return lighting.cascades.y>0.?min(light,airSample(sunMaps[0],lighting.closeMatrix,p)):light;
    }
    float near=sunCover(lighting.closeMatrix,p);
    float a=near*(1.-lighting.localCount.y)*sunCover(lighting.nearMatrix[0],p);
    float b=near*lighting.localCount.y*sunCover(lighting.nearMatrix[1],p);
    float fixedLight=0.;
    if(a>.001)fixedLight+=a*airSample(sunMaps[1],lighting.nearMatrix[0],p);
    if(b>.001)fixedLight+=b*airSample(sunMaps[2],lighting.nearMatrix[1],p);
    float remaining=saturate(1.-a-b);
    if(remaining>.001){
        float blend=lighting.cascades.z;
        if(blend<.999)fixedLight+=remaining*(1.-blend)*airSample(sunMaps[3],lighting.middleMatrix[0],p);
        if(blend>.001)fixedLight+=remaining*blend*airSample(sunMaps[4],lighting.middleMatrix[1],p);
    }
    if(near>.001)fixedLight*=lerp(1.,airSample(sunMaps[0],lighting.closeMatrix,p),near);
    return fixedLight;
}

// A projected patch can fall under a table or a window bar. Sample a
// small footprint above the floor rather than treating it as a point lamp.
float floorSun(float3 p){
    p.y+=.033;
    return .4*sunInAir(p)+.2*(sunInAir(p+float3(.149,0,.03))+
           sunInAir(p+float3(-.055,0,-.146))+sunInAir(p+float3(-.094,0,.116)));
}

float sunVisibility(float3 world,float3 normal){
    float4 cascades=lighting.cascades;
    if(cascades.x<=0.){
        // Smaller scenes can keep a separate map with identical bounds for casters that move.
        float fixedLight=sunFilter(sunMaps[5],lighting.lightMatrix,lighting.sun.w,world,normal);
        return cascades.y>0.?min(fixedLight,sunFilter(sunMaps[0],lighting.closeMatrix,lighting.sun.w,world,normal)):fixedLight;
    }
    // Two maps of each kind, by how far the later one has faded in, and where
    // neither reaches those of the next kind.
    float light=0.,left=1.;
    float near=sunCover(lighting.closeMatrix,world);
    float earlier=near*(1.-lighting.localCount.y)*sunCover(lighting.nearMatrix[0],world);
    float later=near*lighting.localCount.y*sunCover(lighting.nearMatrix[1],world);
    if(earlier+later>.001){
        left-=earlier+later;
        float moving=sunFilter(sunMaps[0],lighting.closeMatrix,cascades.x,world,normal);
        if(moving>0.&&earlier>.001)light+=earlier*min(moving,sunFilter(sunMaps[1],lighting.nearMatrix[0],cascades.x,world,normal));
        if(moving>0.&&later>.001)light+=later*min(moving,sunFilter(sunMaps[2],lighting.nearMatrix[1],cascades.x,world,normal));
        if(left<.001)return light;
    }
    earlier=(1.-cascades.z)*sunCover(lighting.middleMatrix[0],world);
    later=cascades.z*sunCover(lighting.middleMatrix[1],world);
    if(earlier>.001)light+=left*earlier*sunFilter(sunMaps[3],lighting.middleMatrix[0],cascades.y,world,normal);
    if(later>.001)light+=left*later*sunFilter(sunMaps[4],lighting.middleMatrix[1],cascades.y,world,normal);
    left*=1.-earlier-later;
    if(left<.001)return light;
    if(cascades.w<.999)light+=left*(1.-cascades.w)*sunFilter(sunMaps[5],lighting.lightMatrix,lighting.sun.w,world,normal);
    if(cascades.w>.001)light+=left*cascades.w*sunFilter(sunMaps[6],lighting.laterMatrix,lighting.sun.w,world,normal);
    return light;
}
