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
// The grid carries light borrowed through adjoining rooms as well as sky.
// Keep a separate estimate of the directly visible windows for soft shadows,
// colour and specular response. All geometry in the table is building-local.
struct RoomSample {
    float4 field;
    float shade;
    float daylight;
    float sunBounce;
    float sunPool;
    float3 window;
    float reflectedWindow;
    float floorReturn;
    float3 floorRay;
    float aboveFloor;
    float2 floorPoint; // Metres in the building, continuous across doorways.
    float finish;
};
float3 buildingVector(float3 v,float2 cs){
    return float3(v.x*cs.x-v.z*cs.y,v.y,v.z*cs.x+v.x*cs.y);
}
void windowLight(uint i,float3 p,float3 n,float3 sun,float2 lower,float2 upper,
                 float4 reflection,inout RoomSample room){
    float2 xz=roomSpan(roomLight[i]),yw=roomSpan(roomLight[i+1]);
    uint h=roomLight[i+2],info=roomLight[i+3];
    uint axis=h>>16;
    float2 front=(axis<2?float2(1,0):float2(0,1))*((axis&1u)!=0?-1.:1.);
    float2 along=float2(-front.y,front.x);
    float2 halfSize=.5*float2(yw.y,float(h&65535u)*.01);
    float3 delta=float3(xz.x,yw.x,xz.y)-p;
    float depth=dot(front,delta.xz);
    if(depth<=.001)return;
    float area=4.*halfSize.x*halfSize.y;
    float3 pass=float3((info>>uint3(0,8,16))&255u)/255.;
    // A wide casement is an area source. Near a jamb the visible part
    // moves towards the receiver, especially on the wall beside a window.
    float2 edge=clamp(float2(dot(delta.xz,along),delta.y),-halfSize,halfSize);
    float3 ray=delta-float3(along.x*edge.x,edge.y,along.y*edge.x)*(.52/(1.+.38*depth));
    float d2=max(dot(ray,ray),.001);
    float3 toWindow=ray*rsqrt(d2);
    float flux=pass.x*area*saturate(dot(front,toWindow.xz))/(3.14159*d2+area*.87);
    float visible=saturate(pass.z-pass.y);
    room.window+=toWindow*flux;
    room.daylight+=flux*(.34+.66*visible)*(.16+.84*saturate(dot(toWindow,n)));
    // Reflect each opening independently. Two windows on opposite sides
    // must not collapse to one highlight in the middle of a solid wall.
    float aim=dot(front,reflection.xz);
    if(aim>.005){
        float reach=depth/aim;
        float3 diff=reflection.xyz*reach-delta;
        float2 edgeDist=abs(float2(dot(diff.xz,along),diff.y))-halfSize;
        float blur=.017+reach*(.008+.52*reflection.w*reflection.w);
        float2 footprint=(1.-smoothstep(-blur,blur,edgeDist))*saturate(halfSize/blur);
        room.reflectedWindow+=pass.x*footprint.x*footprint.y*(.32+.68*visible)*smoothstep(.005,.09,aim);
    }
    // Energy returned from a sunlit floor spreads beyond the sharp patch
    // produced by the shadow maps. Nearby roofs and balconies limit the sky.
    float facing=dot(front,sun.xz);
    if(facing<=.01)return;
    float horizon=smoothstep(pass.y*.25,pass.y+.065,sun.y);
    float canopy=1.-smoothstep(pass.z-.08,pass.z+.08,sun.y);
    float incident=facing*horizon*canopy;
    room.sunBounce+=flux*incident*(.52+.48*saturate(dot(n,toWindow)));
    // Project the centre of the lit aperture onto the floor. Reject a
    // patch behind a partition, and weight the return by solid angle and
    // the receiving normal. Keep the strongest patch for a shadow test.
    if(sun.y>.055&&incident>0.&&room.aboveFloor>.02){
        float2 hit=delta.xz-sun.xz*((room.aboveFloor+delta.y)/sun.y);
        float2 margin=min(p.xz+hit-lower,upper-p.xz-hit);
        float fit=smoothstep(.0,.42,min(margin.x,margin.y));
        float3 source=float3(hit.x,-room.aboveFloor,hit.y);
        float dist2=max(.01,dot(source,source));
        float3 direction=source*rsqrt(dist2);
        float facingPatch=saturate(dot(n,direction))*saturate(-direction.y);
        float projected=area*facing/max(.12,sun.y);
        float weight=fit*pass.x*incident*area*facingPatch/(3.14159*dist2+projected);
        if(weight>room.floorReturn){
            room.floorRay=source;
            room.floorReturn=weight;
        }
    }
    float travel=depth/facing;
    float2 miss=abs(float2(dot(delta.xz-sun.xz*travel,along),delta.y-sun.y*travel))-halfSize;
    float radius=.18+.14*travel;
    float2 inside=1.-smoothstep(-radius,radius,miss);
    room.sunPool+=incident*pass.x*inside.x*inside.y*saturate(dot(n,sun));
}
float roomOcclusion(uint i,float3 p,float3 n,float3 source){
    float2 x=roomSpan(roomLight[i]),y=roomSpan(roomLight[i+1]),z=roomSpan(roomLight[i+2]);
    float density=float(roomLight[i+3])/255.;
    float2 halfSize=.5*float2(x.y-x.x,z.y-z.x);
    float2 center=.5*float2(x.x+x.y,z.x+z.y);
    float2 delta=p.xz-center;
    float shade=0.;
    if(n.y>.45&&p.y<y.x+.045){
        // A gap beneath the object both broadens the penumbra and moves
        // its centre away from the window. Do not darken its own top.
        float gap=max(0.,y.x-p.y);
        float reach=.065+.47*gap;
        float2 outside=abs(delta+source.xz*gap*.55)-halfSize;
        float2 cover=1.-smoothstep(-reach,reach*1.65,outside);
        float spread=saturate(min(halfSize.x,halfSize.y)/max(.015,gap*.77));
        shade=.79*cover.x*cover.y*spread/(1.+gap*.52);
        // The visible window also casts a much wider, asymmetric shadow.
        // Find the closest approach of the ray between the bottom and top
        // of the blocker. Leave contact on the floor under a raised seat.
        float2 slope=source.xz/max(.42,source.y);
        float h=clamp(-dot(delta,slope)/max(.035,dot(slope,slope)),gap,max(gap,y.y-p.y));
        float2 miss=abs(delta+h*slope)-halfSize;
        float softness=.095+.36*h;
        float2 lit=1.-smoothstep(-softness,softness,miss);
        float strength=saturate(length(source.xz))*saturate((y.y-y.x+.18)/(.46+h*.42));
        shade+=.54*(1.-shade)*lit.x*lit.y*strength;
    }
    // Only the wall facing the object receives its side shadow.
    if(abs(n.y)<.85){
        float2 gap=abs(delta)-halfSize;
        float3 v=float3(max(gap,0.),max(0.,max(y.x-p.y,p.y-y.y)));
        float dist=length(v);
        // Cushions and rounded cupboard fronts lie inside their own coarse
        // bounds. Do not cut a shadow into them as the normal turns.
        float receive=smoothstep(-.038,.022,max(gap.x,gap.y))
                     *smoothstep(.0,.18,dot(-delta,n.xz))*(1.-smoothstep(.46,.85,abs(n.y)));
        shade=max(shade,receive*(.40*(1.-smoothstep(.01,.58,dist))+.26*(1.-smoothstep(.0,.13,dist))));
    }
    return 1.-density*shade;
}
// Step through the wall lining in plan only. Storey boundaries are the
// finished floor elevations: tilting a normal must never move a furniture
// sample through the floor into daylight or the room below. Keep a few
// millimetres of tolerance for contact geometry and the world transform.
float3 roomOffset(float3 face){
    return float3(.20*face.x,.004,.20*face.z);
}
bool roomIn(uint house,float3 at,float3 face,float4 reflection,out RoomSample room){
    room=(RoomSample)0;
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
        float2 y=roomSpan(roomLight[r+4]);
        float storeyY=asfloat(roomLight[base+4*k]);
        // Only the room with probes down to the street owns the recess.
        float floorY=k==0?min(storeyY,y.x):storeyY;
        if(q.y<floorY)continue;
        float topY=k+1<storeys?asfloat(roomLight[base+4*k+4]):asfloat(roomMap[h+9]);
        float3 lower=float3(x.x,floorY,z.x),upper=float3(x.y,topY,z.y);
        x=roomSpan(roomLight[r+2]);z=roomSpan(roomLight[r+3]);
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
        float4 light=lerp(a,b,f.z);
        light.w*=light.w;light.w*=light.w;
        // Sample positions are local, but the material normals and the sun
        // are in the world. Apply the inverse of the world-to-room rotation.
        float2 back=float2(turn.x,-turn.y);
        room.field=float4(buildingVector(light.xyz,back),light.w);
        float3 n=buildingVector(face,turn),p=q-roomOffset(n);
        room.aboveFloor=max(0.,p.y-floorY);
        room.floorPoint=p.xz;
        room.finish=frac(dot(asfloat(uint2(roomMap[h+8],roomMap[h+10])),float2(.413,.257))+(storeyY-asfloat(roomLight[base]))*.403);
        // Keep the corner falloff attached to the actual boundaries rather
        // than to the sampling grid, whose insets vary from room to room.
        float3 wall=max(0.,min(p-lower,upper-p));
        float3 edge=(1.-smoothstep(.015,.83,wall))*(1.-abs(n));
        float3 seam=(1.-smoothstep(.048,.234,wall))*(1.-abs(n));
        room.shade=(1.-.31*edge.x)*(1.-.34*edge.y)*(1.-.31*edge.z)
                 *(1.-.22*seam.x)*(1.-.25*seam.y)*(1.-.22*seam.z);
        uint offset=roomLight[r+7];
        if(offset!=0){
            uint start=base+offset,counts=roomLight[start];
            ++start;
            float3 sun=buildingVector(lighting.sun.xyz,turn);
            float4 mirror=float4(buildingVector(reflection.xyz,turn),reflection.w);
            [loop]for(uint j=0;j<(counts&65535u);++j)
                windowLight(start+4*j,p,n,sun,lower.xz,upper.xz,mirror,room);
            room.floorRay=buildingVector(room.floorRay,back);
            start+=4*(counts&65535u);
            float3 source=room.window*rsqrt(.0004+dot(room.window,room.window));
            float nearby=1.-smoothstep(12.,20.,distance(lighting.observer.xyz,at));
            float occlusion=1.;
            if(nearby>0.){
                [loop]for(uint j=0;j<(counts>>16);++j)
                    occlusion*=roomOcclusion(start+4*j,p,n,source);
            }
            room.shade*=lerp(1.,max(.19,occlusion),nearby);
            room.window=buildingVector(room.window,back);
        }
        return true;
    }
    return false;
}
// The light of the room in front of a surface, which faces along `face`: where
// it comes from, and how much. False in the open.
bool roomAt(float3 p,float3 face,float4 reflection,out RoomSample light){
    light=(RoomSample)0;
    uint2 size=uint2(roomMap[3]&0xffffu,roomMap[3]>>16);
    if(size.x==0)return false;
    // A step off the surface lies in the room, not in the wall between two.
    float3 at=p+roomOffset(face);
    float2 cell=(at.xz-asfloat(uint2(roomMap[0],roomMap[1])))*asfloat(roomMap[2]);
    if(any(cell<0)||any(cell>=float2(size)))return false;
    uint names=roomMap[RoomCells+uint(cell.y)*size.x+uint(cell.x)];
    [loop]for(;names!=0;names>>=8)if(roomIn((names&255u)-1,at,face,reflection,light))return true;
    return false;
}
bool roomAt(float3 p,float3 face,out RoomSample light){
    return roomAt(p,face,float4(0,0,0,1),light);
}
// What of it falls on a surface with that normal. The curve is Geomerics' fit
// to light from one side: never below zero, and right at both ends.
float roomShare(float4 light,float3 n){
    float one=saturate(length(light.xyz));
    float towards=.5+.5*dot(light.xyz,n)/max(one,1e-4);
    float even=(1.-one)/(1.+one),power=1.+2.*one;
    return light.w*(even+(1.-even)*(power+1.)*pow(max(towards,1e-4),power));
}
// Takes the place of diffuseEnvironment indoors. Daylight in a room is some
// fiftieth of that outside, and eyes get used to it: the curve does that for
// them. `open` is how bright the place looks next to the open air. A room whose
// windows face the sun also has some of its light, off the floor and walls.
float3 roomEnvironment(RoomSample room,float3 n,float3 sunAtReceiver,out float open){
    float diffuse=3.08*sqrt(max(roomShare(room.field,n),0.));
    diffuse/=1.+.56*diffuse;
    float window=1.-rcp(1.+3.65*room.daylight);
    float warm=saturate(.68*room.sunBounce+.21*room.sunPool);
    // Keep light borrowed through open doors in interior rooms. Only
    // redistribute the diffuse level in rooms with a visible aperture.
    float aperture=saturate(10.*length(room.window));
    diffuse*=1.-.19*aperture;
    open=saturate(diffuse+.92*window+warm)*room.shade;
    // Near the opening keep the colour of the sky. Light reaching a
    // sheltered surface has mostly reflected off plaster and the floor.
    float3 sky=skyIrradiance();
    float ground=saturate(.55-.54*n.y)*saturate(1.-room.aboveFloor*.23);
    float3 tint=lerp(float3(1.08,1.,.93),float3(1.28,1.,.74),ground);
    float3 bounced=lerp(sky,dot(sky,float3(.2126,.7152,.0722))*tint,.77);
    float3 indirect=bounced*diffuse+sky*float3(.96,1.035,1.12)*1.19*window;
    indirect+=sunAtReceiver*float3(1.,.82,.60)*warm*.35;
    indirect+=sunAtReceiver*float3(.295,.225,.155)*room.floorReturn;
    return indirect*room.shade;
}
