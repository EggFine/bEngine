#include "Modules/Physics/Scene.hpp"
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace be::physics {
void startJolt(){
    struct Runtime {
        Runtime(){
            JPH::RegisterDefaultAllocator();
            JPH::Factory::sInstance=new JPH::Factory;
            JPH::RegisterTypes();
        }
        ~Runtime(){JPH::UnregisterTypes();delete JPH::Factory::sInstance;JPH::Factory::sInstance=nullptr;}
    };
    static Runtime runtime;
}
struct Shape::Impl {JPH::RefConst<JPH::Shape> shape;};
namespace {
// Rounded edges make contacts cheaper and steadier. A small thing keeps its size.
float rounding(float least){return std::min(.01f,least*.2f);}
void need(bool good,const char* what){if(!good)throw std::invalid_argument(what);}
JPH::RefConst<JPH::Shape> built(const JPH::ShapeSettings& settings){
    settings.SetEmbedded();
    const auto made=settings.Create();
    if(made.HasError())throw std::invalid_argument("Invalid physics shape: "+std::string(made.GetError().c_str()));
    return made.Get();
}
bool finite(glm::vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
}
#define MADE(...) Shape made;made.impl=std::make_shared<Impl>(Impl{__VA_ARGS__});return made
Shape Shape::box(glm::vec3 half){
    startJolt();
    need(finite(half)&&half.x>0&&half.y>0&&half.z>0,"Invalid box");
    MADE(built(JPH::BoxShapeSettings(j(half),rounding(std::min({half.x,half.y,half.z})))));
}
Shape Shape::sphere(float radius){
    startJolt();
    need(std::isfinite(radius)&&radius>0,"Invalid sphere");
    MADE(built(JPH::SphereShapeSettings(radius)));
}
Shape Shape::capsule(float radius,float half){
    startJolt();
    need(std::isfinite(radius)&&std::isfinite(half)&&radius>0&&half>0,"Invalid capsule");
    MADE(built(JPH::CapsuleShapeSettings(half,radius)));
}
Shape Shape::cylinder(float radius,float half){
    startJolt();
    need(std::isfinite(radius)&&std::isfinite(half)&&radius>0&&half>0,"Invalid cylinder");
    MADE(built(JPH::CylinderShapeSettings(half,radius,rounding(std::min(radius,half)))));
}
Shape Shape::hull(std::span<const glm::vec3> points,unsigned corners){
    startJolt();
    need(points.size()>=4&&corners>=8,"A hull takes four points and eight corners at least");
    for(const auto& p:points)need(finite(p),"Invalid hull point");
    // The ends of the axes and the corners of a cube first, then an even spread.
    corners=std::min(corners,unsigned(JPH::ConvexHullShape::cMaxPointsInHull));
    std::vector<uint32_t> kept;
    const auto farthest=[&](glm::vec3 way){
        uint32_t best=0;float most=glm::dot(points[0],way);
        for(uint32_t i=1;i<points.size();++i)if(const float d=glm::dot(points[i],way);d>most){most=d;best=i;}
        if(std::ranges::find(kept,best)==kept.end())kept.push_back(best);
    };
    for(int axis=0;axis<3;++axis)for(float s:{-1.f,1.f}){glm::vec3 way{};way[axis]=s;farthest(way);}
    for(int i=0;i<8;++i)farthest({i&1?1.f:-1.f,i&2?1.f:-1.f,i&4?1.f:-1.f});
    const unsigned spread=corners*2;
    for(unsigned i=0;i<spread&&kept.size()<corners;++i){
        const float y=1-2*(float(i)+.5f)/float(spread),r=std::sqrt(1-y*y),a=2.39996323f*float(i);
        farthest({r*std::cos(a),y,r*std::sin(a)});
    }
    JPH::Array<JPH::Vec3> hull;
    glm::vec3 low=points[kept[0]],high=low;
    for(auto i:kept){hull.push_back(j(points[i]));low=glm::min(low,points[i]);high=glm::max(high,points[i]);}
    const auto size=high-low;
    MADE(built(JPH::ConvexHullShapeSettings(hull,rounding(std::min({size.x,size.y,size.z})*.5f))));
}
Shape Shape::compound(std::span<const Part> parts){
    startJolt();
    need(!parts.empty(),"An empty compound");
    if(parts.size()==1)return parts[0].shape.at(parts[0].position,parts[0].rotation);
    JPH::StaticCompoundShapeSettings settings;
    for(const auto& p:parts){
        need(bool(p.shape)&&finite(p.position),"Invalid part of a compound");
        settings.AddShape(j(p.position),j(glm::normalize(p.rotation)),p.shape.impl->shape);
    }
    MADE(built(settings));
}
Shape Shape::at(glm::vec3 position,glm::quat rotation) const {
    need(bool(impl)&&finite(position),"Invalid shape");
    if(position==glm::vec3(0)&&rotation==glm::quat(1,0,0,0))return *this;
    MADE(built(JPH::RotatedTranslatedShapeSettings(j(position),j(glm::normalize(rotation)),impl->shape)));
}
Shape Shape::scaled(float by) const {
    need(bool(impl)&&std::isfinite(by)&&by>0,"Invalid shape");
    if(by==1)return *this;
    const auto scaled=impl->shape->ScaleShape(JPH::Vec3::sReplicate(by));
    if(scaled.HasError())throw std::invalid_argument("Invalid physics shape: "+std::string(scaled.GetError().c_str()));
    MADE(scaled.Get());
}
#undef MADE
float Shape::volume() const {return impl?impl->shape->GetVolume():0;}
glm::vec3 Shape::low() const {return impl?g(impl->shape->GetLocalBounds().mMin+impl->shape->GetCenterOfMass()):glm::vec3(0);}
glm::vec3 Shape::high() const {return impl?g(impl->shape->GetLocalBounds().mMax+impl->shape->GetCenterOfMass()):glm::vec3(0);}
const JPH::Shape* Access::shape(const Shape& s){return s.impl?s.impl->shape.GetPtr():nullptr;}
}
