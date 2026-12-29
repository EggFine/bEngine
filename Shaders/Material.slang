struct UVTransform
{
    float4 offsetScale;
    float4 cosSin;
};

struct PointLight
{
    float4 positionRadius;
    float4 colorIntensity;
    float4 spot; // Direction the light faces, and the cosine of the outer half angle. Zero W lights all around.
};
// A focused centre and a broad spill from the reflector. Fade both to
// zero before the edge of the projection, even on a nearby white wall.
float spotCone(float4 spot,float3 toLight)
{
    if(spot.w<=0)return 1;
    float c=-dot(toLight,spot.xyz)*rsqrt(max(1e-7,dot(toLight,toLight)));
    float r2=saturate((1.-c)/max(1.-spot.w,1e-5));
    return (.56*exp2(-12.*r2)+.38*exp2(-4.1*r2)+.06)*(1.-smoothstep(.29,1.,r2));
}

struct Lighting
{
    float4x4 lightMatrix; // The whole scene's shadow map, or the earlier of the distant ones.
    float4 sun;
    float4 radianceDay;
    float4 sky;
    float4 localCount; // Lights, and how far the later near shadow map has faded in.
    PointLight lights[8];
    float4x4 previousViewProjection;
    float4 previousSurface;
    float4 motion;
    float4 reflection; // RT shadows, RT reflections, primary and secondary plane heights
    float4x4 captureProjection;
    float4 mirrorInfo; // one layer's texel size, projection depth coefficients
    float4 climate; // cloud cover, optical density, precipitation, surface water
    float4 flow; // integrated XZ advection and current wind
    float4 cloudLayer; // lower height, upper height, scale, volume enabled
    float4 air; // haze, environment enabled, GI strength, baked sun confidence
    float4 skyTint;
    float4 hazeTint; // and the height above which haze thins
    float4 observer; // camera position and active diagnostic view
    float4 gridMin;
    float4 gridSize;
    float4x4 closeMatrix; // The near map of casters that move.
    float4 sunBody;
    float4 moonBody;
    float4x4 laterMatrix;     // The later distant map.
    float4x4 nearMatrix[2];   // Earlier and later, of the near casters that stay put.
    float4x4 middleMatrix[2];
    float4 cascades; // Half widths of the near and middle maps in metres, how far the later middle and distant ones have
                     // faded in. Without cascades zero, whether casters that move have a map, and zeros.
    float4x4 spotMatrix; // localCount.z is light index + 1, .w is the texel size.
    float4 surfaceWater; // sealed, porous, soil, puddles
#ifdef BENGINE_OBJECT_PALETTE
    float4x4 pose[64];
    float4x4 previousPose[64];
    float4 deformation[192];
    float4 previousDeformation[192];
#endif
};
[[vk::binding(0,2)]] ConstantBuffer<Lighting> lighting;
[[vk::binding(1,2)]] Sampler2D environmentMap;
// Extra character palettes: per actor 64 current transforms, then 64 previous ones.
[[vk::binding(16,2)]] StructuredBuffer<float4x4> actorPalettes;

struct Surface
{
    float4 base;
    float4 emissionCutoff;
    float4 factors;     // metallic, roughness, normal scale, occlusion strength
    float4 flags;       // unlit, double-sided, UV1 mask, alpha mode
    UVTransform transform[5];
    uint4 maps;         // sceneTextures index: base color, metallic-roughness, normal, occlusion
    uint4 moreMaps;     // x emission, y flags: water / no AO map / no emission map
};
// One record per scene part. Indirect draws pass its index as the first
// instance, so each vertex shader receives it through SV_VulkanInstanceID.
struct DrawRecord
{
    float4 originHeight; // glTF node origin and vertical span. Negative span marks placed geometry.
    float2 placement;    // Placed geometry: scale*(cos yaw, sin yaw).
    uint material;
    // Bit 0: sphere bounds the part, so occlusion culling may skip it. Bit 1: it
    // grows, see growth(). From bit 8: its draw distance in quarters of a metre.
    uint flags;
    float4 sphere;       // World centre and radius, with a margin for wind and jitter.
};
[[vk::binding(0,1)]] StructuredBuffer<DrawRecord> drawRecords;
[[vk::binding(1,1)]] StructuredBuffer<Surface> surfaces;
// Casters that move, then the near, middle and distant maps, each earlier and
// later. The earlier distant one can be the map of the whole scene.
// The last layer is the shadow of the first active spotlight.
[[vk::binding(2,1)]] Sampler2DShadow sunMaps[8];
[[vk::binding(4,1)]] Sampler2D sceneTextures[];

// Only the first active projector gets a shadow map. Other local lights
// remain independent of its index (a muzzle flash may precede the spot).
bool projectedLight(int index){return int(lighting.localCount.z)==index+1;}
float spotTest(float3 world){
    float4 p=mul(lighting.spotMatrix,float4(world,1));
    if(p.z<=0.||p.z>=p.w||any(abs(p.xy)>p.w))return 0.;
    return sunMaps[7].SampleCmpLevelZero(p.xy*(.5/p.w)+.5,p.z/p.w);
}
float localPower(PointLight lamp,float3 toLight){
    float dist2=dot(toLight,toLight);
    float reach2=lamp.positionRadius.w*lamp.positionRadius.w;
    if(dist2>=reach2)return 0.;
    float fraction=dist2/reach2;
    float radial=1.-(lamp.spot.w>0.?fraction*fraction:fraction);
    float energy=lamp.colorIntensity.w*radial*radial*spotCone(lamp.spot,toLight)/(.39+dist2);
    // Compress just the near-field peak. Far from an emitter the
    // inverse-square response and finite range are retained.
    return energy/(1.+energy*(lamp.spot.w>0.?.255:.085));
}
float spotVisibility(float3 world,float3 normal,PointLight lamp){
    float3 toLight=lamp.positionRadius.xyz-world;
    float nl=dot(normal,toLight);
    float texel=lighting.localCount.w;
    float distance=max(.04,-dot(toLight,lamp.spot.xyz));
    float3 offset=normal*sign(nl)*(.001+texel*distance*.95);
    float4 p=mul(lighting.spotMatrix,float4(world+offset,1));
    if(p.z<=0.||p.z>=p.w||any(abs(p.xy)>p.w))return 0.;
    float2 uv=p.xy*(.5/p.w)+.5;
    float depth=p.z/p.w;
    // For a perspective projection, reciprocal depth is affine over
    // a plane. Correct the comparison at each tap on sloping receivers.
    float farZ=lamp.positionRadius.w;
    float dz=.04*farZ/(farZ-.04);
    float2 projected=mul(lighting.spotMatrix,float4(normal,0)).xy;
    float slope=(1.-lamp.spot.w*lamp.spot.w)/max(.0025,lamp.spot.w*lamp.spot.w);
    float2 gradient=2.*dz*projected*slope*1.1*sign(nl)/max(abs(nl),distance*.15);
    depth-=dz*(.65*texel+.0005/distance)/distance;
    // Estimate blocker separation with depth comparisons. A contact
    // stays crisp while a more distant blocker casts a broader penumbra.
    float gap=dz/distance;
    float separation=0.;
    [unroll]for(int k=0;k<4;++k){
        float2 shift=float2((k&1)!=0?1.:-1.,(k&2)!=0?1.:-1.)*texel*1.55;
        float z=depth+dot(gradient,shift);
        separation+=1.-sunMaps[7].SampleCmpLevelZero(uv+shift,z-gap*.12);
        separation+=1.-sunMaps[7].SampleCmpLevelZero(uv+shift,z-gap*.65);
    }
    float radius=texel*(1.15+.48*separation);
    float sum=0.;
    [unroll]for(int k=0;k<16;++k){
        float angle=float(k)*2.399963;
        float2 shift=float2(cos(angle),sin(angle))*sqrt((float(k)+.5)/16.)*radius;
        sum+=sunMaps[7].SampleCmpLevelZero(uv+shift,depth+dot(gradient,shift));
    }
    return sum/16.;
}

// Every entry point that draws scene parts calls useDraw first: vertex shaders
// with SV_VulkanInstanceID, fragment shaders with the flat index they were given.
// The lower 22 bits name the part. The rest is zero unless what is drawn of it
// is changing: bits 0 to 5 are what the version that comes has of the pixels, in
// 64ths, bit 6 marks the version that goes, bit 7 a change from or to nothing.
static uint drawIndex;
static uint drawChange;
static uint surfaceIndex;
void useDraw(uint id)
{
    drawIndex=id&0x3fffff;
    drawChange=id>>22;
    surfaceIndex=drawRecords[drawIndex].material;
}
#define part drawRecords[drawIndex]
#define material surfaces[surfaceIndex]
#define baseMap sceneTextures[NonUniformResourceIndex(material.maps.x)]
#define metalRoughMap sceneTextures[NonUniformResourceIndex(material.maps.y)]
#define normalMap sceneTextures[NonUniformResourceIndex(material.maps.z)]
#define aoMap sceneTextures[NonUniformResourceIndex(material.maps.w)]
#define emissionMap sceneTextures[NonUniformResourceIndex(material.moreMaps.x)]

// Placed geometry uses the same rotation and scale as the cluster bounds
// in Cull.slang. Both the main pass and the sun pass need the translation.
float3 placedVector(float3 v)
{
    const float2 cs = part.placement;
    return float3(v.x*cs.x+v.z*cs.y, v.y*length(cs), v.z*cs.x-v.x*cs.y);
}
float3 placedPosition(float3 v)
{
    return part.originHeight.w < 0 ? placedVector(v) + part.originHeight.xyz : v;
}

// Parts that grow do so instead of dissolving where nothing takes their place.
bool grows() { return (part.flags&2)!=0; }

// Fragment shaders of the scene and of its depth prepass call this with the
// pixel's position. While a part changes, the version that comes and the one
// that goes share out the pixels: each has exactly those the other discards.
// The pattern stands still, except where the camera's jitter tells that frames
// are accumulated: then it changes with them and averages out.
void dissolve(float2 pixel)
{
    if (drawChange==0 || ((drawChange&128)!=0 && grows())) return;
    const float2 at=floor(pixel)+floor(lighting.motion.xy*float2(97,61));
    const float n=frac(52.9829189*frac(dot(at,float2(.06711056,.00583715))));
    const bool comes=n<float(drawChange&63)/64;
    if (comes==((drawChange&64)!=0)) discard;
}

// How much of a part that grows there is, from 0 to 1, for the scale of its
// vertices about its origin: it shrinks to nothing towards the end of its draw
// distance, and grows from nothing where it is added in view.
float growth(float3 eye)
{
    const uint flags=part.flags;
    if ((flags&2)==0) return 1;
    const float reach=float(flags>>8)*.25;
    float share=saturate((reach-distance(eye,part.originHeight.xyz))/(.35*reach));
    if ((drawChange&128)!=0)
    {
        const float come=float(drawChange&63)/64;
        share*=(drawChange&64)!=0?1-come:come;
    }
    return share*(2-share);
}

float2 texCoords(float4 st, uint slot)
{
    float2 uv = (uint(material.flags.z) & (1u<<slot)) != 0 ? st.zw : st.xy;
    UVTransform transform = material.transform[slot];
    uv *= transform.offsetScale.zw;
    return transform.offsetScale.xy + uv * transform.cosSin.x + float2(-uv.y,uv.x) * transform.cosSin.y;
}
