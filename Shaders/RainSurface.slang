// World-space wet-surface response shared by pavement, puddles and water.
// Returns the two surface derivatives and a short-lived impact highlight.
float impactHash(float2 cell){
    float3 p=frac(cell.xyx*float3(.1031,.11269,.13787));
    p+=dot(p,p.yzx+19.19);
    return frac((p.x+p.y)*p.z);
}
float3 wetRing(float2 p,float seconds,float rain,float pixel){
    float2 cell=floor(p);
    float tick=seconds*1.54+impactHash(cell)*15.;
    float age=frac(tick);
    // Each new impact changes centre, strength and timing. Both endpoints
    // of the pulse have zero weight to avoid seams when the cell recycles.
    float2 seed=cell+floor(tick)*float2(51.3,17.7);
    float size=impactHash(seed+7.);
    float2 d=frac(p)-(.32+.36*float2(impactHash(seed),impactHash(seed+21.)));
    float r=length(d);
    float delta=r-.302*age*(.91+.17*size);
    float amount=saturate(4.*(rain+.15-impactHash(seed+57.)))*(.48+.52*size);
    float envelope=amount*smoothstep(.0,.037,age)*(1.-smoothstep(.35,.98,age))*(1.-smoothstep(.245,.32,r));
    // A short crown precedes a widening ring and a weaker trailing wave.
    // Resolve each band only while its wavelength spans at least two pixels.
    float detail=1.-smoothstep(.008,.028,pixel);
    float wave=sin(delta*107.)*exp(-abs(delta)*32.);
    float behind=delta+.048;
    wave+=.47*detail*sin(behind*154.)*exp(-abs(behind)*35.)*smoothstep(.08,.28,age);
    wave*=1.-smoothstep(.019,.056,pixel);
    float crown=exp(-abs(r-.19*age)*85.)*(1.-smoothstep(.054,.23,age));
    float spray=crown+.085*abs(wave)*detail;
    return float3(d*rsqrt(dot(d,d)+.00007)*wave,spray)*envelope;
}
float3 rainImpact(float2 world,float seconds,float rain,float distance,float footprint){
    if(rain<.001||distance>=16.||footprint>.052)return 0.;
    float3 a=wetRing(world*2.05,seconds,rain,footprint*2.05);
    float3 b=wetRing(world.yx*3.14+18.21,seconds*1.29,rain,footprint*3.14);
    float3 c=wetRing(world*4.3-7.48,seconds*1.56,rain,footprint*4.3);
    float aa=1.-smoothstep(.003,.052,footprint);
    return (a+.65*b.yxz+.39*aa*c)*aa*(1.-smoothstep(4.,16.,distance))*sqrt(rain);
}
