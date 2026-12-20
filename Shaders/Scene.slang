// Vertex colors are linear. The last channel selects the sandbox material.
struct Frame
{
    float4x4 viewProjection;
    float4 rotation;
    float4 eyeTime;
    float4 screen;  // width, height, manual sRGB encode, wireframe
};
[[vk::push_constant]] ConstantBuffer<Frame> frame;

struct Vertex
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float4 color : COLOR0;
};

struct Varying
{
    float4 clip : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 color : COLOR0;
};

float3 rotateBy(float3 v, float4 q)
{
    return v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

[shader("vertex")]
Varying vertexMain(Vertex v)
{
    Varying o;
    o.world = rotateBy(v.position, frame.rotation);
    o.normal = rotateBy(v.normal, frame.rotation);
    o.color = v.color;
    o.clip = v.color.w < -0.5 ? float4(v.position, 1) : mul(frame.viewProjection, float4(o.world, 1));
    return o;
}

float hash(float2 p)
{
    float3 v = frac(float3(p.xyx) * float3(0.1031,0.11369,0.13787));
    v += dot(v, v.yzx + 19.19);
    return frac((v.x + v.y) * v.z);
}

float3 studio(float2 uv)
{
    float2 p = uv - float2(0.47, 0.39);
    p.x *= frame.screen.x / frame.screen.y;
    float halo = exp(-3.2 * dot(p,p));
    float edge = exp(-15 * dot(p + float2(0.31,0.19),p + float2(0.31,0.19)));
    return float3(0.006,0.011,0.016) + float3(0.024,0.047,0.071) * halo +
           float3(0.019,0.032,0.04) * edge;
}

float3 floorColor(float3 p, float2 uv)
{
    float r = length(p.xz);
    float2 grid = p.xz * 1.25;
    float2 d = abs(frac(grid - 0.5) - 0.5) / max(fwidth(grid), 0.0001);
    float lines = (1 - smoothstep(0,1.0,min(d.x,d.y))) * exp(-0.11 * r*r);
    float3 c = float3(0.016,0.023,0.031) + lines * float3(0.019,0.023,0.029);
    float sheen = exp(-0.2 * (p.x+1.8)*(p.x+1.8) - 0.49 * (p.z+2.5)*(p.z+2.5));
    c += float3(0.051,0.079,0.10) * sheen;
    float rim = max(r-1.62,0);
    c *= 0.17 + 0.83 * (1 - exp(-2.6*rim));
    c += float3(0.13,0.032,0.001) * exp(-9*rim) * (0.52 + 0.48*saturate(p.z));
    c *= 0.93 + 0.14 * hash(floor(p.xz * 900));
    return lerp(c, studio(uv), smoothstep(3.2,10.0,r));
}

// Analytic area lights reflected by polished surfaces in the test studio.
float softbox(float3 dir, float3 center, float3 up, float2 extent, float blur)
{
    float3 z = normalize(center);
    float3 x = normalize(cross(up,z));
    float3 y = cross(z,x);
    float forward = dot(z,dir);
    float2 xy = abs(float2(dot(x,dir), dot(y,dir))) / max(0.001, forward);
    float2 a = 1.0 - smoothstep(extent-blur, extent+blur, xy);
    return a.x * a.y * saturate(forward * 10);
}

float3 lights(float3 dir, float blur)
{
    float3 y = float3(0,1,0);
    float3 c = lerp(float3(0.009,0.014,0.022), float3(0.21,0.31,0.45), saturate(dir.y*0.5+0.5));
    c *= 0.35 + 0.65 * smoothstep(0.02,0.25,abs(dir.y+0.12));
    c += float3(3.9,3.65,3.25) * softbox(dir,float3(-0.8,0.9,0.5),y,float2(0.58,0.14),blur);
    c += float3(2.1,3.35,5.5) * softbox(dir,float3(0.95,0.15,-0.4),y,float2(0.15,1.4),blur);
    c += float3(2.7,3.4,4.4) * softbox(dir,float3(-0.84,0.2,-0.68),y,float2(0.14,1.0),blur);
    c += float3(1.6,0.78,0.3) * softbox(dir,float3(0.4,0.4,0.94),y,float2(0.11,0.55),blur);
    c += float3(3.3,3.5,3.9) * softbox(dir,float3(0,1,-0.27),float3(0,0,1),float2(1.1,0.23),blur);
    return c;
}

float3 jewel(float3 p, float3 n, float3 v, float3 data)
{
    float3 bary = float3(data.yz,1-data.y-data.z);
    float edge = min(bary.x,min(bary.y,bary.z));
    float angle = abs(dot(n,v));
    float facet = frac(data.x + dot(n,float3(0.5,0.27,0.41))*1.3);
    float heat = 0.9 + 0.12 * sin(2 * frame.eyeTime.w);
    float3 internal = refract(-v,n,0.63);
    float3 path = p + internal * (0.42 + 0.25*facet);
    float fire = exp(-24*dot(path.xy,path.xy));
    float seam = exp(-54*abs(dot(path,float3(0.25,1,0.7)) + 0.08));
    float3 c = lerp(float3(0.15,0.009,0.003),float3(2.25,0.52,0.019),facet*facet);
    c *= heat * (0.32 + 0.68*angle);
    c += float3(3.6,0.93,0.067) * fire + float3(0.82,0.155,0.009) * seam;
    c += float3(3.0,0.98,0.088) * exp(-30*dot(p.xy,p.xy));
    c += float3(4,1.8,0.33) * (1 - smoothstep(0.0,0.023,edge));
    c += lights(reflect(-v,n),0.052) * (0.028 + 0.44 * pow(1-angle,3));
    return c;
}

float3 shade(float3 p, float3 n, float3 v, float3 albedo, int material)
{
    float3 key = normalize(float3(-0.49,0.85,0.43));
    float3 rim = normalize(float3(0.68,0.49,-0.77));
    float facing = saturate(dot(v,n));
    float metallic = material == 1 ? 0.93 : 0.43;
    float gloss = material == 1 ? 0.074 : 0.21;
    float3 f0 = lerp(float3(0.048),albedo,metallic);
    float3 fresnel = f0 + (1-f0)*pow(1-facing,5);
    float3 diffuse = (1-metallic)*albedo;
    float3 c = diffuse * (float3(0.26,0.33,0.46) + 1.18*saturate(dot(n,key)) +
                           float3(0.22,0.43,0.65)*saturate(dot(n,rim)));
    c += lights(normalize(reflect(-v,n) + p*0.36),gloss) * fresnel;
    float3 fromCore = normalize(-p);
    float inner = saturate(dot(n,fromCore));
    float reflection = pow(saturate(dot(reflect(-v,n),fromCore)),12);
    float brightness = 1.0 + 0.09 * sin(2 * frame.eyeTime.w);
    c += float3(1.0,0.27,0.033) * (0.21*inner + 1.58*reflection) *
         brightness * (0.38 + albedo) / max(0.33,dot(p,p));
    if (material == 5)
    {
        float r = length(p.xz);
        c *= 0.36 + 0.008*sin(178*r);
        c += float3(0.18,0.052,0.007) * exp(-3.8*r*r);
    }
    return c * (0.64 + 0.36 * smoothstep(-1.97,-1.56,p.y));
}

[shader("fragment")]
float4 fragmentMain(Varying i) : SV_Target
{
    float2 uv = i.clip.xy / frame.screen.xy;
    float3 v = normalize(frame.eyeTime.xyz - i.world);
    float3 n = normalize(i.normal);
    int kind = int(round(i.color.w));
    float3 c;
    if (kind < 0) c = studio(uv);
    else if (kind == 4) c = floorColor(i.world,uv);
    else if (frame.screen.w > 0) c = kind == 2 ? i.color.rgb : float3(0.045,0.26,0.39);
    else if (kind == 2) c = i.color.rgb;
    else if (kind == 3) c = jewel(i.world,n,v,i.color.xyz);
    else c = shade(i.world,n,v,i.color.rgb,kind);
    if (frame.screen.w == 0 && kind != 3)
    {
        float4 center = mul(frame.viewProjection,float4(0,0,0,1));
        float2 d = (2*uv - 1 - center.xy/center.w) * center.w / frame.viewProjection[0][0];
        d.y *= frame.screen.y / frame.screen.x;
        float visibility = kind < 0 ? 1.0 : 1.0 - smoothstep(-0.3,0.3,i.world.z);
        c += float3(0.72,0.18,0.017) * exp(-5.9*dot(d,d)) * visibility;
    }
    // Soft highlight roll-off, with the final transfer handled by the sRGB target.
    c = max(c,0);
    c = saturate((c * (2.51*c+0.03)) / (c * (2.43*c+0.59)+0.14));
    c *= 1.0 - 0.48 * dot(uv - 0.5, uv - 0.5);
    c = saturate(c + (hash(i.clip.xy)-0.5) * 0.002);
    if (frame.screen.z > 0) c = pow(c,1.0/2.2);
    return float4(c,1);
}
