// Per-building height fields stay aligned across floating origin shifts.
[[vk::binding(17,2)]] StructuredBuffer<uint> roomMap;
[[vk::binding(18,2)]] StructuredBuffer<uint> roomLight;
static const uint RoomHouses=8,RoomHouseWords=16,RoomCells=RoomHouses+RoomHouseWords*256;

float rainColumn(uint start,int2 cell,int2 size,float height){
    if(any(cell<0)||any(cell>=size))return 0.;
    return asfloat(roomLight[start+uint(cell.x+cell.y*size.x)])>height ? 1. : 0.;
}
// Fraction under cover, and a narrow strip along each drip edge.
float2 rainShelter(float3 point){
    uint2 size=uint2(roomMap[3]&65535u,roomMap[3]>>16);
    if(size.x==0)return 0.;
    float2 cell=(point.xz-asfloat(uint2(roomMap[0],roomMap[1])))*asfloat(roomMap[2]);
    if(any(cell<0)||any(cell>=float2(size)))return 0.;
    uint names=roomMap[RoomCells+uint(cell.y)*size.x+uint(cell.x)];
    float cover=0.;
    [loop]for(;names!=0;names>>=8){
        uint h=RoomHouses+RoomHouseWords*((names&255u)-1u);
        uint index=roomMap[h+15];
        if(index==0)continue;
        float3 p=point-asfloat(uint3(roomMap[h],roomMap[h+1],roomMap[h+2]));
        float2 cs=asfloat(uint2(roomMap[h+3],roomMap[h+4]));
        float2 lo=asfloat(uint2(roomLight[index],roomLight[index+1]));
        float2 q=(float2(p.x*cs.x-p.z*cs.y,p.z*cs.x+p.x*cs.y)-lo)*asfloat(roomLight[index+2])-.5;
        uint extent=roomLight[index+3];
        int2 dims=int2(extent&65535u,extent>>16);
        if(any(q< -1.)||any(q>=float2(dims)))continue;
        int2 a=int2(floor(q));
        float2 t=frac(q);
        uint start=index+4;
        float y=p.y+.035;
        float first=lerp(rainColumn(start,a,dims,y),rainColumn(start,a+int2(1,0),dims,y),t.x);
        float last=lerp(rainColumn(start,a+int2(0,1),dims,y),rainColumn(start,a+int2(1,1),dims,y),t.x);
        cover=max(cover,lerp(first,last,t.y));
        if(cover>=.999)return float2(1.,0.);
    }
    return float2(smoothstep(.06,.94,cover),1.-smoothstep(.05,.39,abs(cover-.41)));
}

float rainSky(float3 p){
    if(lighting.gridSize.w<.5)return 1.;
    float3 index=(p-lighting.gridMin.xyz)/lighting.gridMin.w;
    if(any(index<0)||any(index>lighting.gridSize.xyz-1.))return 1.;
    float3 uv=(index+.5)/lighting.gridSize.xyz;
    uv.y=(1.+uv.y)/3.;
    return smoothstep(.16,.68,indirectGrid.SampleLevel(uv,0.).a);
}
