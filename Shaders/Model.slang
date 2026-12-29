#include "Material.slang"
#include "Environment.slang"
#include "Rooms.slang"
#include "SunVisibility.slang"
#ifdef BENGINE_RAY_QUERY
[[vk::binding(2,2)]] RaytracingAccelerationStructure geometry;
#endif

struct Frame
{
    float4x4 viewProjection;
    float4 overlay;
    float4 eyeTime;
    float4 screen;
};
[[vk::push_constant]] ConstantBuffer<Frame> frame;

struct Vertex
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float4 color : COLOR0;
    [[vk::location(3)]] float2 uv : TEXCOORD0;
    [[vk::location(4)]] float4 tangent : TANGENT;
    [[vk::location(5)]] float2 uv1 : TEXCOORD1;
};

struct Varying
{
    float4 clip : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 tex : TEXCOORD2;
    float4 tangent : TEXCOORD3;
    float4 color : COLOR0;
    nointerpolation uint draw : DRAWINDEX;
};

[shader("vertex")]
Varying vertexMain(Vertex v, uint id : SV_VulkanInstanceID)
{
    useDraw(id);
    Varying o;
    o.draw = id;
    o.world = placedPosition(v.position);
    o.clip = mul(frame.viewProjection,float4(o.world,1));
    const bool placed = part.originHeight.w < 0;
    o.normal = placed ? placedVector(v.normal) : v.normal;
    o.tangent = float4(placed ? placedVector(v.tangent.xyz) : v.tangent.xyz, v.tangent.w);
    o.tex = float4(v.uv,v.uv1);
    o.color = v.color;
    return o;
}

float3 mappedNormal(Varying v)
{
    float3 n = normalize(v.normal);
    float2 uv = texCoords(v.tex,2);
    // XY only, so two-channel BC5 maps work: Z follows from unit length.
    float2 xy = normalMap.Sample(uv).xy * 2 - 1;
    float3 map = float3(xy, sqrt(saturate(1 - dot(xy, xy))));
    map.xy *= material.factors.z;
    float3 t = v.tangent.xyz;
    float handedness = v.tangent.w;
    if (abs(handedness) < 0.1)
    {
        // Recover a tangent frame for indexed glTF meshes without TANGENT.
        float3 dx = ddx(v.world), dy = ddy(v.world);
        float2 a = ddx(uv), b = ddy(uv);
        float det = a.x*b.y - a.y*b.x;
        t = (dx*b.y - dy*a.y)*sign(det);
        float3 bitan = (dy*a.x - dx*b.x)*sign(det);
        handedness = sign(dot(cross(n,t),bitan));
    }
    t -= n*dot(n,t);
    if (dot(t,t)<1e-18 || handedness==0) return n;
    t = normalize(t);
    return normalize(t*map.x+handedness*cross(n,t)*map.y+n*map.z);
}

float visibility(float3 point, float3 normal)
{
#ifdef BENGINE_RAY_QUERY
    // Keep one copy of the shadow filter for raster-only receivers
    // and for the moving and cutout casters left out of the TLAS.
    if (lighting.reflection.x!=0.) {
        RayDesc ray;
        ray.Origin = point + normal * (lighting.sun.w * 0.00008);
        ray.Direction = lighting.sun.xyz;
        ray.TMin = lighting.sun.w * 0.00003;
        ray.TMax = lighting.sun.w * 2.05;
        RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE> query;
        query.TraceRayInline(geometry, RAY_FLAG_NONE, 0xff, ray);
        while (query.Proceed()) {}
        if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT) return 0;
    }
#endif
    return sunVisibility(point,normal);
}

#ifdef BENGINE_RAY_QUERY
// Only explicit water receivers opt in. Static placed instances have an
// RGB8 diffuse proxy in the TLAS. Flat meshes share instance zero, so a
// hit there uses ambient illumination rather than inventing a material.
// Misses preserve the exact environment/room reflection.
float3 waterReflection(float3 world,float3 normal,float3 direction,float3 sky,
                       float3 ambient,float3 fresnel,float roughness)
{
    if (lighting.reflection.y==0. || (material.moreMaps.y&1u)==0u) return sky;
    RayDesc ray;
    ray.Origin=world+normal*(lighting.sun.w*.00008);
    ray.Direction=direction;
    ray.TMin=lighting.sun.w*.00003;
    ray.TMax=lighting.sun.w*2.05;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> hit;
    hit.TraceRayInline(geometry,RAY_FLAG_NONE,0xff,ray);
    while(hit.Proceed()) {}
    if(hit.CommittedStatus()!=COMMITTED_TRIANGLE_HIT)return sky;
    uint id=hit.CommittedInstanceID();
    float3 tint=float3(id&255u,(id>>8)&255u,(id>>16)&255u);
    tint=saturate((tint-1.)/254.);
    float3 surface=id==0u ? ambient : tint*tint*ambient;
    return surface*fresnel*(1.-.68*roughness);
}
#endif

static const float PI = 3.14159265;

float2 skyUV(float3 direction)
{
    return float2(0.514 + atan2(direction.x,-direction.z)/(2*PI),
                  clamp(0.54 - asin(clamp(direction.y,-1,1))/PI,0.001,0.999));
}

float3 atmosphere(float3 direction, float3 panorama)
{
    float day = lighting.radianceDay.w;
    float warm = lighting.sky.x;
    float horizon = pow(saturate(1-abs(direction.y)),4);
    float sun = saturate(dot(direction,lighting.sun.xyz));
    float3 skyTint = lerp(float3(0.017,0.038,0.086),float3(0.98,1.13,1.30),day);
    skyTint = lerp(skyTint,float3(1.29,0.38,0.11),warm*(0.58+0.41*horizon));
    float3 c = panorama*skyTint;
    c += lerp(float3(0.006,0.013,0.025),float3(0.08,0.105,0.13),day)*horizon;
    float disk = smoothstep(0.99971,0.99978,sun);
    c += lighting.radianceDay.xyz*(0.072*pow(sun,7)+0.56*pow(sun,96)+5*disk);
    return c;
}

float3 stars(float3 direction)
{
    float2 grid = skyUV(direction)*float2(820,410);
    float2 cell = floor(grid);
    float3 a = frac(cell.xyx*float3(0.145,0.398,0.775));
    a += dot(a,a.zyx+27.19);
    float3 r = frac((a.xxy+a.yzz)*a.zyx);
    float2 p = frac(grid) - (0.15+0.70*r.xy);
    float brightness = pow(r.z,42) * exp(-86*dot(p,p)) * smoothstep(0.08,0.36,direction.y);
    return brightness*(1-smoothstep(0.01,0.39,lighting.radianceDay.w))*float3(0.37,0.49,0.74);
}

float3 lightSurface(Varying input, float3 base, float3 n, float3 eye, float facing)
{
    const float3 sun = lighting.sun.xyz;
    const float3 view = normalize(eye-input.world);
    const float3 h = normalize(sun+view);
    const float3 orm = metalRoughMap.Sample(texCoords(input.tex,1)).rgb;
    float ao=1.;
    if ((material.moreMaps.y&2u)==0u && material.factors.w!=0.)
        ao=lerp(1,aoMap.Sample(texCoords(input.tex,3)).r,material.factors.w);
    const float metallic = saturate(orm.b*material.factors.x);
    float roughness = clamp(orm.g*material.factors.y,0.075,1.0);
    // Surface water darkens porous ground and narrows the specular lobe.
    // Keep dry materials underneath roofs, including recessed entrances.
    if(environmentEnabled() && lighting.climate.w>.001 && n.y>0.) {
        float wet=saturate(lighting.climate.w*n.y)*(1.-rainShelter(input.world).x);
        base*=1.-.23*wet*(1.-metallic);
        roughness=lerp(roughness,min(.23,roughness),.78*wet);
    }
    const float nv = max(0.001,saturate(dot(n,view)));
    const float nl = saturate(dot(n,sun));
    const float nh = saturate(dot(n,h));
    const float3 f0 = lerp(float3(0.04),base,metallic);
    const float3 f = f0 + (1-f0)*pow(1-saturate(dot(h,view)),5);
    float alpha = roughness*roughness;
    float a2 = alpha*alpha;
    float d = 1 + nh*nh*(a2-1);
    // Height-correlated Smith GGX visibility.
    float g = 0.5 / max(nl*sqrt(nv*nv*(1-a2)+a2)+nv*sqrt(nl*nl*(1-a2)+a2),1e-5);
    float3 spec = a2*f*g/max(d*d,1e-6);
    float3 diffuse = (1-metallic)*base;
    float sunLight = (nl>0 || material.flags.w==1) ? visibility(input.world,normalize(input.normal)*facing) : 0;
    float3 direct = ((1-f)*diffuse + spec) * nl;
    if (material.flags.w==1) direct += diffuse*saturate(dot(-n,sun))*0.48;
    float day = lighting.radianceDay.w;
    float warmth = lighting.sky.x;
    float3 reflectedDir = reflect(-view,n);
    float3 ambient = lerp(float3(0.14,0.092,0.063),float3(0.27,0.38,0.54),saturate(n.y*0.55+0.45));
    ambient *= lerp(float3(0.12,0.19,0.34),float3(1.10,1.07,1),day);
    ambient *= lerp(float3(1),float3(1.09,0.83,0.76),warmth);
    float3 env = lighting.sky.y>0 ? environmentMap.SampleLevel(skyUV(reflectedDir),2+roughness*8).rgb :
                                  lerp(float3(0.12,0.096,0.08),float3(0.69,0.86,1),saturate(reflectedDir.y*.5+.5));
    float3 envF = f0+(max(1-roughness,f0)-f0)*pow(1-nv,5);
    float3 reflection = atmosphere(reflectedDir,env)*envF*(1-0.68*roughness);
    float3 irradiance=weatherSun(input.world);
    if(environmentEnabled()){
        reflection=weatherSky(reflectedDir)*envF*(1.-.68*roughness);
        RoomSample room;
        if(roomAt(input.world,normalize(input.normal)*facing,float4(reflectedDir,roughness),room)) {
            float openness;
            ambient=roomEnvironment(room,n,irradiance,openness);
            reflection*=saturate(.08+.36*openness+room.reflectedWindow);
        } else ambient=diffuseEnvironment(input.world,n,irradiance);
    }
#ifdef BENGINE_RAY_QUERY
    reflection=waterReflection(input.world,n,reflectedDir,reflection,ambient,envF,roughness);
#endif
    float3 result = (ambient*diffuse+reflection)*ao + direct*irradiance*sunLight;
    for (int j=0; j<int(lighting.localCount.x); ++j)
    {
        PointLight light = lighting.lights[j];
        float3 L = light.positionRadius.xyz-input.world;
        float d2 = max(dot(L,L),0.001);
        float power=localPower(light,L);
        if(power<=0.)continue;
        float3 l = L*rsqrt(d2);
        float nlLocal = saturate(dot(n,l));
        // Zero contribution: skip PCF and the specular lobe entirely.
        if(nlLocal==0.)continue;
        if(projectedLight(j))power*=spotVisibility(input.world,normalize(input.normal)*facing,light);
        float nhLocal = saturate(dot(n,normalize(view+l)));
        float dLocal = 1 + nhLocal*nhLocal*(a2-1);
        float gLocal = 0.5 / max(nlLocal*sqrt(nv*nv*(1-a2)+a2)+nv*sqrt(nlLocal*nlLocal*(1-a2)+a2),1e-4);
        float3 specLocal = f0 * gLocal * a2 / max(dLocal*dLocal,1e-5);
        result += light.colorIntensity.rgb * power * nlLocal * (diffuse + specLocal) * ao;
    }
    float3 emission=material.emissionCutoff.rgb;
    if ((material.moreMaps.y&4u)==0u && any(emission!=0.))
        emission*=emissionMap.Sample(texCoords(input.tex,4)).rgb;
    result+=emission;
    float distance = length(eye-input.world);
    if(environmentEnabled())return weatherFog(result,input.world,-view,distance);
    float haze = 1-exp(-0.034*distance/lighting.sun.w);
    float3 scatter = lerp(float3(0.065,0.12,0.25),float3(0.48,0.65,0.79),day);
    scatter += 0.84*lighting.radianceDay.rgb * pow(saturate(dot(-view,sun)),6);
    return lerp(result, scatter,haze);
}

// Depth prepass. Discards exactly the pixels fragmentMain discards.
[shader("fragment")]
void depthMain(Varying i, bool front : SV_IsFrontFace)
{
    useDraw(i.draw);
    dissolve(i.clip.xy);
    if (!front && material.flags.y == 0) discard;
    if (material.flags.w==1 && (baseMap.Sample(texCoords(i.tex,0))*material.base*i.color).a<material.emissionCutoff.w) discard;
}

[shader("fragment")]
float4 fragmentMain(Varying i, bool front : SV_IsFrontFace) : SV_Target
{
    useDraw(i.draw);
    dissolve(i.clip.xy);
    if (!front && material.flags.y == 0) discard;
    float4 base = baseMap.Sample(texCoords(i.tex,0))*material.base*i.color;
    if (material.flags.w==1 && base.a<material.emissionCutoff.w) discard;
    float3 c;
    if (material.flags.x>1.5)
    {
        float3 dir = normalize(i.world-frame.eyeTime.xyz);
        c = environmentEnabled()?weatherBackdrop(dir):atmosphere(dir,base.rgb)+stars(dir);
    }
    else if (material.flags.x>0.5) c = base.rgb;
    else if (frame.screen.w>0) c = float3(0.055,0.50,0.72);
    else
    {
        float facing = front ? 1.0 : -1.0;
        c = max(lightSurface(i,base.rgb,mappedNormal(i)*facing,frame.eyeTime.xyz,facing),0);
    }
    return float4(min(c,64000.0),material.flags.w==2 ? base.a : 1.0);
}
