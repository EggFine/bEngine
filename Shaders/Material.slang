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
    float4x4 lightMatrix;
    float4 sun;
    float4 radianceDay;
    float4 sky;
    float4 localCount; // Lights, near cascade zoom (or dynamic texel size), snapped XY centre.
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
    float4 hazeTint;
    float4 observer; // camera position and active diagnostic view
    float4 gridMin;
    float4 gridSize;
    float4x4 closeMatrix;
    float4 sunBody;
    float4 moonBody;
#ifdef BENGINE_OBJECT_PALETTE
    float4x4 pose[64];
    float4x4 previousPose[64];
    float4 deformation[192];
    float4 previousDeformation[192];
#endif
};
[[vk::binding(0,2)]] ConstantBuffer<Lighting> lighting;
[[vk::binding(1,2)]] Sampler2D environmentMap;

struct Surface
{
    float4 base;
    float4 emissionCutoff;
    float4 factors;     // metallic, roughness, normal scale, occlusion strength
    float4 flags;       // unlit, double-sided, UV1 mask, alpha mode
    UVTransform transform[5];
};
[[vk::binding(0,1)]] Sampler2D baseMap;
[[vk::binding(1,1)]] Sampler2D metalRoughMap;
[[vk::binding(2,1)]] Sampler2D normalMap;
[[vk::binding(3,1)]] Sampler2D aoMap;
[[vk::binding(4,1)]] Sampler2D emissionMap;
[[vk::binding(5,1)]] ConstantBuffer<Surface> material;
[[vk::binding(6,1)]] Sampler2D shadowMap;
[[vk::binding(7,1)]] Sampler2D movingShadowMap;

float2 texCoords(float4 st, uint slot)
{
    float2 uv = (uint(material.flags.z) & (1u<<slot)) != 0 ? st.zw : st.xy;
    UVTransform transform = material.transform[slot];
    uv *= transform.offsetScale.zw;
    return transform.offsetScale.xy + uv * transform.cosSin.x + float2(-uv.y,uv.x) * transform.cosSin.y;
}
