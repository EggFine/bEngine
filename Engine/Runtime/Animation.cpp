#include "Runtime/Animation.hpp"
#include "Modules/Motion/Adjust.hpp"
#include <algorithm>
#include <stdexcept>

namespace be::play {
namespace {
const motion::Clip& get(const motion::Library& lib,int id) {
    if (size_t(id)>=lib.clips().size()) throw std::out_of_range("Animation clip");
    return lib.clips()[id];
}
}
void Animator::markers(int clip,std::vector<Marker> list) {
    const auto& c=get(library_,clip);
    for (auto& m:list) if (!(m.at>=0 && m.at<c.count/library_.rate())) throw std::invalid_argument("Marker outside clip");
    std::stable_sort(list.begin(),list.end(),[](auto& a,auto& b){return a.at<b.at;});
    markers_[clip]=std::move(list);
}
void Animator::play(int id,float seconds,bool restart) {
    get(library_,id);
    if (!restart && id==clip_) return;
    if (!(seconds>=0 && std::isfinite(seconds))) throw std::invalid_argument("Animation fade");
    fade_=clip_<0?0:seconds;
    from_=pose_;
    clip_=id;
    time_=elapsed_=0;
    if (!fade_) pose_=library_.sample(clip_,0).pose;
}
bool Animator::finished() const {
    if (clip_<0) return true;
    const auto& c=get(library_,clip_);
    return !c.loop && time_>=(c.count-1)/library_.rate();
}
Playback Animator::advance(float dt) {
    if (!(dt>=0 && dt<=10)) throw std::invalid_argument("Animation step");
    const auto& c=get(library_,clip_);
    Playback out;
    const float period=c.count/library_.rate();
    if (dt>1024*period) throw std::invalid_argument("Too many animation loops");
    float left=dt;
    while (left>0 && time_<period) {
        const float end=std::min(time_+left,period);
        const auto a=library_.sample(clip_,time_).root;
        const auto b=end>=period?library_.frame(c.first+c.count-1).root:library_.sample(clip_,end).root;
        auto d=out.delta.toWorld(a.toLocal({b.x,0,b.z}));
        out.delta={d.x,d.z,motion::wrapAngle(out.delta.yaw+b.yaw-a.yaw)};
        for (auto& m:markers_[clip_]) if (m.at>=time_ && m.at<end) out.events.push_back(m.name);
        left=end==period?left-(period-time_):0;
        time_=end>=period && c.loop?0:end;
    }
    elapsed_+=dt;
    out.frame=library_.sample(clip_,time_);
    auto& p=out.frame.pose;
    if (elapsed_<fade_) {
        float t=motion::smoothstep(0,fade_,elapsed_);
        p.pelvis=motion::lerp(from_.pelvis,p.pelvis,t);
        for (size_t i=0;i<library_.skeleton().size();++i) p.rotation[i]=motion::blend(from_.rotation[i],p.rotation[i],t);
    }
    pose_=p;
    return out;
}
void reach(const motion::Skeleton& s,motion::Pose& p,int tip,motion::Vec3 target,motion::Vec3 pole,float weight) {
    using namespace motion;
    if (s.size()>MaxJoints || size_t(tip)>=s.size() || !(weight>=0 && weight<=1)) throw std::invalid_argument("IK tip");
    const int mid=s.joints[tip].parent;
    const int base=mid>0?s.joints.at(mid).parent:-1;
    if (base<0 || base>=mid || mid>=tip) throw std::invalid_argument("IK chain");
    Placement at;
    place(s,p,at);
    const auto start=at.position[base];
    auto joint=bend(start,target,length(s.joints[mid].offset),length(s.joints[tip].offset),pole);
    const auto rotateTo=[&](int i,int child,Vec3 end) {
        auto q=between(at.position[child]-at.position[i],end-at.position[i])*at.rotation[i];
        int parent=s.joints[i].parent;
        if (parent>=0) q=inverse(at.rotation[parent])*q;
        p.rotation[i]=blend(p.rotation[i],q,weight);
    };
    rotateTo(base,mid,joint);
    place(s,p,at);
    rotateTo(mid,tip,target);
}
void applyPose(scene::Registry& r,std::span<const scene::Entity> nodes,const motion::Skeleton& s,const motion::Pose& p) {
    if (s.size()!=nodes.size() || s.size()>motion::MaxJoints) throw std::invalid_argument("Skeleton instance");
    for (size_t i=0;i<nodes.size();++i) {
        auto t=r.local(nodes[i]);
        auto v=i?s.joints[i].offset:p.pelvis;
        auto q=p.rotation[i];
        t.position={v.x,v.y,v.z};
        t.rotation={q.w,q.x,q.y,q.z};
        r.set(nodes[i],t);
    }
}
} // namespace be::play
