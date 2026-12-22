// Daylight inside buildings, see Renderer/RoomLight.hpp. Include after
// Environment.slang. A map of the ground names the buildings over each of its
// cells. A building has a table per storey that finds the room.
[[vk::binding(17,2)]] StructuredBuffer<uint> roomMap;
[[vk::binding(18,2)]] StructuredBuffer<uint> roomLight;
static const uint RoomHouses=8,RoomHouseWords=16,RoomCells=RoomHouses+RoomHouseWords*256;

float2 roomSpan(uint word){return .01*float2(word&0xffffu,word>>16);}
float4 roomPoint(uint word){
    float4 bytes=float4((word>>uint4(0,8,16,24))&255u);
    return float4((bytes.xyz-128.)/127.,bytes.w/255.);
}
bool roomIn(uint house,float3 at,out float4 light){
    light=0;
    uint h=RoomHouses+RoomHouseWords*house;
    float3 q=at-asfloat(uint3(roomMap[h],roomMap[h+1],roomMap[h+2]));
    float2 turn=asfloat(uint2(roomMap[h+3],roomMap[h+4]));
    q=float3(q.x*turn.x-q.z*turn.y,q.y,q.z*turn.x+q.x*turn.y)-asfloat(uint3(roomMap[h+5],roomMap[h+6],roomMap[h+7]));
    if(any(q<0)||any(q>=asfloat(uint3(roomMap[h+8],roomMap[h+9],roomMap[h+10]))))return false;
    uint base=roomMap[h+11],storeys=roomMap[h+12];
    uint k=min(uint(q.y*asfloat(roomMap[h+14])),storeys-1);
    [loop]while(k>0&&q.y<asfloat(roomLight[base+4*k]))--k;
    [loop]while(k+1<storeys&&q.y>=asfloat(roomLight[base+4*k+4]))++k;
    uint names=roomLight[base+roomLight[base+4*k+1]+uint(q.z)*roomMap[h+13]+uint(q.x)];
    uint rooms=base+roomLight[base+4*k+2];
    [loop]for(;names!=0;names>>=8){
        uint r=rooms+8*((names&255u)-1);
        float2 x=roomSpan(roomLight[r]),z=roomSpan(roomLight[r+1]);
        if(q.x<x.x||q.x>=x.y||q.z<z.x||q.z>=z.y)continue;
        x=roomSpan(roomLight[r+2]);z=roomSpan(roomLight[r+3]);
        float2 y=roomSpan(roomLight[r+4]);
        uint3 count=(roomLight[r+5]>>uint3(0,8,16))&255u;
        float3 first=float3(x.x,y.x,z.x);
        float3 grid=saturate((q-first)/max(float3(x.y,y.y,z.y)-first,.01))*(float3(count)-1.);
        uint3 low=min(uint3(grid),max(count,2u)-2u);
        float3 f=grid-float3(low);
        uint3 next=min(count-1u,1u)*uint3(1u,count.x,count.x*count.y);
        uint i=base+roomLight[r+6]+low.x+count.x*(low.y+count.y*low.z);
        float4 a=lerp(lerp(roomPoint(roomLight[i]),roomPoint(roomLight[i+next.x]),f.x),
                      lerp(roomPoint(roomLight[i+next.y]),roomPoint(roomLight[i+next.y+next.x]),f.x),f.y);
        i+=next.z;
        float4 b=lerp(lerp(roomPoint(roomLight[i]),roomPoint(roomLight[i+next.x]),f.x),
                      lerp(roomPoint(roomLight[i+next.y]),roomPoint(roomLight[i+next.y+next.x]),f.x),f.y);
        light=lerp(a,b,f.z);
        light.w*=light.w;light.w*=light.w;
        return true;
    }
    return false;
}
// The light of the room in front of a surface, which faces along `face`: where
// it comes from, and how much. False in the open.
bool roomAt(float3 p,float3 face,out float4 light){
    light=0;
    uint2 size=uint2(roomMap[3]&0xffffu,roomMap[3]>>16);
    if(size.x==0)return false;
    // A step off the surface lies in the room, not in the wall between two.
    float3 at=p+face*.2;
    float2 cell=(at.xz-asfloat(uint2(roomMap[0],roomMap[1])))*asfloat(roomMap[2]);
    if(any(cell<0)||any(cell>=float2(size)))return false;
    uint names=roomMap[RoomCells+uint(cell.y)*size.x+uint(cell.x)];
    [loop]for(;names!=0;names>>=8)if(roomIn((names&255u)-1,at,light))return true;
    return false;
}
// What of it falls on a surface with that normal. The curve is Geomerics' fit
// to light from one side: never below zero, and right at both ends.
float roomShare(float4 light,float3 n){
    float one=length(light.xyz);
    float towards=.5+.5*dot(light.xyz,n)/max(one,1e-4);
    float even=(1.-one)/(1.+one),power=1.+2.*one;
    return light.w*(even+(1.-even)*(power+1.)*pow(max(towards,1e-4),power));
}
// Takes the place of diffuseEnvironment indoors. Daylight in a room is some
// fiftieth of that outside, and eyes get used to it: the curve does that for
// them. `open` is how bright the place looks next to the open air. A room whose
// windows face the sun also has some of its light, off the floor and walls.
float3 roomEnvironment(float4 light,float3 n,float3 sunAtReceiver,out float open){
    open=4.*sqrt(max(roomShare(light,n),0.));
    open/=1.+.6*open;
    float sunny=saturate(dot(light.xyz,lighting.sun.xyz));
    // Much of it has been on the ground and on walls, which are not blue.
    float3 sky=skyIrradiance();
    sky=lerp(sky,dot(sky,float3(.2126,.7152,.0722))*float3(1.05,1.,.92),.7);
    return (sky+.1*sunny*sunAtReceiver*float3(1.,.91,.77))*open;
}
