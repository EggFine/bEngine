// A receiver on the repeatable, texel-aligned light grid has a bias in
// world units proportional to one texel, independent of the size of the town.
float sunFilter(float3 world,float3 normal,bool close,float scale,float texel){
    float worldTexel=2.*lighting.sun.w*texel/scale;
    float nl=dot(normal,lighting.sun.xyz);
    float3 offset=normal*sign(nl)*(.20+.57*(1.-saturate(abs(nl))))*worldTexel;
    float4 p=mul(close?lighting.closeMatrix:lighting.lightMatrix,float4(world+offset,1));
    float2 uv=p.xy*.5+.5;
    if(any(uv<0.)||any(uv>1.)||p.z<0.||p.z>1.)return 1.;
    float z=p.z-(.25+.29*(1.-saturate(abs(nl))))*worldTexel/(3.9*lighting.sun.w);
    float2 pos=uv/texel-.5;
    float2 center=floor(pos+.5);
    float2 shift=pos-center;
    float sum=0.,weights=0.;
    [unroll]for(int y=-1;y<=1;y++)[unroll]for(int x=-1;x<=1;x++){
        float2 delta=float2(x,y);
        float2 w=max(1.5-abs(delta-shift),0.);
        float2 q=(center+delta+.5)*texel;
        float depth=close?movingShadowMap.SampleLevel(q,0).r:shadowMap.SampleLevel(q,0).r;
        sum+=w.x*w.y*step(z,depth);
        weights+=w.x*w.y;
    }
    return sum/max(.001,weights);
}

float sunVisibility(float3 world,float3 normal){
    float zoom=lighting.localCount.y;
    if(zoom>1.){
        float2 coord=mul(lighting.closeMatrix,float4(world,1)).xy;
        float seam=smoothstep(.76,.985,max(abs(coord.x),abs(coord.y)));
        if(seam<1.){
            uint w,h;
            movingShadowMap.GetDimensions(w,h);
            float local=sunFilter(world,normal,true,zoom,1./float(w));
            if(seam<.001)return local;
            return lerp(local,sunFilter(world,normal,false,1.,lighting.sky.w),seam);
        }
        return sunFilter(world,normal,false,1.,lighting.sky.w);
    }
    // Smaller scenes can keep a separate animated map with identical bounds.
    float fixedLight=sunFilter(world,normal,false,1.,lighting.sky.w);
    return zoom>0.?min(fixedLight,sunFilter(world,normal,true,1.,zoom)):fixedLight;
}
