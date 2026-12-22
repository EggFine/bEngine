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
// 0 outside a spot light's cone, 1 inside its inner 45 percent, smooth between.
float spotCone(float4 spot,float3 toLight)
{
    if(spot.w<=0)return 1;
    float c=dot(-normalize(toLight),spot.xyz);
    float inner=lerp(spot.w,1.,.45);
    float t=saturate((c-spot.w)/max(inner-spot.w,1e-4));
    return t*t*(3-2*t);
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
    uint4 moreMaps;     // emission
};
// One record per scene part. Indirect draws pass its index as the first
// instance, so each vertex shader receives it through SV_VulkanInstanceID.
struct DrawRecord
{
    float4 originHeight; // glTF node origin and vertical span. Negative span marks placed geometry.
    float2 placement;    // Placed geometry: scale*(cos yaw, sin yaw).
    uint material;
    uint flags;          // Bit 0: sphere bounds the part, so occlusion culling may skip it.
    float4 sphere;       // World centre and radius, with a margin for wind and jitter.
};
[[vk::binding(0,1)]] StructuredBuffer<DrawRecord> drawRecords;
[[vk::binding(1,1)]] StructuredBuffer<Surface> surfaces;
// Casters that move, then the near, middle and distant maps, each earlier and
// later. The earlier distant one can be the map of the whole scene.
[[vk::binding(2,1)]] Sampler2DShadow sunMaps[7];
[[vk::binding(4,1)]] Sampler2D sceneTextures[];

// Every entry point that draws scene parts calls useDraw first: vertex shaders
// with SV_VulkanInstanceID, fragment shaders with the flat index they were given.
static uint drawIndex;
static uint surfaceIndex;
void useDraw(uint id)
{
    drawIndex=id;
    surfaceIndex=drawRecords[id].material;
}
#define part drawRecords[drawIndex]
#define material surfaces[surfaceIndex]
#define baseMap sceneTextures[NonUniformResourceIndex(material.maps.x)]
#define metalRoughMap sceneTextures[NonUniformResourceIndex(material.maps.y)]
#define normalMap sceneTextures[NonUniformResourceIndex(material.maps.z)]
#define aoMap sceneTextures[NonUniformResourceIndex(material.maps.w)]
#define emissionMap sceneTextures[NonUniformResourceIndex(material.moreMaps.x)]

float2 texCoords(float4 st, uint slot)
{
    float2 uv = (uint(material.flags.z) & (1u<<slot)) != 0 ? st.zw : st.xy;
    UVTransform transform = material.transform[slot];
    uv *= transform.offsetScale.zw;
    return transform.offsetScale.xy + uv * transform.cosSin.x + float2(-uv.y,uv.x) * transform.cosSin.y;
}
