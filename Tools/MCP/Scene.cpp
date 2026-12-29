#include "Tools.hpp"
#include "Preview.hpp"
#include <algorithm>
#include <cmath>

namespace be::mcp {
namespace {
using play::Prefab;

Json surfaceFields() {
    return {{"name",string(128)},{"color",array(number(0,1),3,3)},{"roughness",number(0,1)},
            {"metallic",number(0,1)},{"emission",number(0,128)}};
}
Json partFields() {
    return {{"name",string(128)},{"parent",integer(-1,255)},{"material",integer(0,63)},
            {"position",array(number(-10000,10000),3,3)},{"scale",array(number(.001,1000),3,3)},
            {"rotation",array(number(-1,1),4,4)},{"body",integer(-1,2)},{"visible",flag()},
            {"mesh",string(240)},{"sound",string(240)},{"intensity",number(0,1e6)},{"radius",number(.001,10000)}};
}
const Json& sceneSchema() {
    static const auto schema=object({{"materials",array(object(surfaceFields()),64,1)},
                                     {"parts",array(object(partFields()),256)}},{"materials","parts"});
    return schema;
}
Json vec(glm::vec3 v) { return {v.x,v.y,v.z}; }
glm::vec3 xyz(const Json& v) { return {v.at(0).get<float>(),v.at(1).get<float>(),v.at(2).get<float>()}; }

Json encode(const Prefab& scene) {
    Json materials=Json::array(),parts=Json::array();
    for (auto& m:scene.materials)
        materials.push_back({{"name",m.name},{"color",vec(m.color)},{"roughness",m.roughness},
                             {"metallic",m.metallic},{"emission",m.emission}});
    for (auto& p:scene.parts) {
        const auto& t=p.transform;
        auto r=t.rotation;
        parts.push_back({{"name",p.name},{"parent",p.parent},{"material",p.material},
                         {"position",vec(t.position)},{"scale",vec(t.scale)},{"rotation",{r.x,r.y,r.z,r.w}},
                         {"mesh",p.mesh},{"sound",p.sound},{"intensity",p.intensity},{"radius",p.radius},
                         {"body",p.body},{"visible",p.visible}});
    }
    return {{"materials",std::move(materials)},{"parts",std::move(parts)}};
}

void checkLayout(const Prefab& scene) {
    scene.validate();
    std::vector<glm::mat4> world;
    world.reserve(scene.parts.size());
    for (auto& p:scene.parts) {
        auto matrix=p.transform.matrix();
        if (p.parent!=-1) matrix=world.at(p.parent)*matrix;
        for (auto& col:{matrix[0],matrix[1],matrix[2],matrix[3]})
            if (!(glm::length(col)<=1e5f)) throw std::invalid_argument("World transform exceeds preview bounds");
        world.push_back(matrix);
    }
}
Prefab decode(const Json& data) {
    Prefab scene;
    scene.materials.reserve(data.at("materials").size());
    scene.parts.reserve(data.at("parts").size());
    for (auto& m:data.at("materials")) {
        auto& s=scene.materials.emplace_back();
        s.name=m.value("name",s.name);
        if (m.contains("color")) s.color=xyz(m.at("color"));
        s.roughness=m.value("roughness",s.roughness);
        s.metallic=m.value("metallic",s.metallic);
        s.emission=m.value("emission",s.emission);
    }
    for (auto& part:data.at("parts")) {
        auto& p=scene.parts.emplace_back();
        p.name=part.value("name",p.name);
        p.parent=part.value("parent",p.parent);
        p.material=part.value("material",p.material);
        if (part.contains("position")) p.transform.position=xyz(part.at("position"));
        if (part.contains("scale")) p.transform.scale=xyz(part.at("scale"));
        if (part.contains("rotation")) {
            auto& q=part.at("rotation");
            p.transform.rotation={q.at(3).get<float>(),q.at(0).get<float>(),q.at(1).get<float>(),q.at(2).get<float>()};
        }
        p.body=part.value("body",p.body);
        p.visible=part.value("visible",p.visible);
        p.mesh=part.value("mesh",p.mesh);
        p.sound=part.value("sound",p.sound);
        p.intensity=part.value("intensity",p.intensity);
        p.radius=part.value("radius",p.radius);
    }
    checkLayout(scene);
    return scene;
}

Json readScene(const Document& d) {
    auto scene=Prefab::parse(d.bytes);
    if (scene.parts.size()>256 || scene.materials.size()>64) throw std::invalid_argument("Scene too large for MCP");
    auto data=encode(scene);
    validate(data,sceneSchema(),"scene");
    checkLayout(scene);
    return data;
}

Json saveScene(Project& project,const Document& old,const Json& data,bool dryRun) {
    auto scene=decode(data);
    auto out=project.save(old,scene.text(),dryRun);
    if (dryRun) out["scene"]=encode(scene);
    return out;
}

Result preview(const Prefab& prefab, int steps, bool image) {
    if (std::ranges::count_if(prefab.parts,[](auto& p){return p.body>=0;})>64)
        throw std::invalid_argument("Preview supports up to 64 bodies");
    AssetManager assets;
    play::PrefabPreview sim(prefab,assets);
    for (int i=0;i<steps;++i) scene::simulate(sim.scene,*sim.world,1./60);
    Json parts=Json::array();
    std::vector<glm::mat4> matrices;
    for (size_t i=0;i<sim.nodes.size();++i) {
        auto matrix=sim.scene.worldMatrix(sim.nodes[i]);
        const auto& p=prefab.parts[i];
        if (!(glm::length(matrix[3])<1e7f)) throw std::runtime_error("Simulation left preview bounds");
        matrices.push_back(matrix);
        parts.push_back({{"index",i},{"name",p.name},{"position",vec(matrix[3])},{"visible",p.visible}});
    }
    auto& stats=sim.world->stats();
    return {{{"parts",parts},{"steps",steps},{"hz",60},{"bodiesIncludingGround",stats.bodies},
             {"awake",stats.awake},{"contactOverflow",stats.full},
             {"representation","Oriented box proxies, world metres, ground at Y=0, no mesh or sound assets loaded"}},
            image?renderBoxes(prefab,matrices):std::string{}};
}
} // namespace

void addSceneTools(Catalog& tools,Project& project) {
    auto file=path(".beprefab");
    add(tools,"scene_read","Read a prefab as editable materials and parts with a revision token.",
        Access::Read,object({{"path",file}},{"path"}),[&](const Json& a) {
            auto d=project.read(a.at("path"),".beprefab");
            return Json{{"path",d.path},{"revision",d.revision},{"scene",readScene(d)}};
        });
    add(tools,"scene_preview","Simulate exactly one of path or scene at 60 Hz, return world positions and a PNG box view. "
        "Defaults to zero steps. Set image false for telemetry only.",Access::Read,
        object({{"path",file},{"scene",sceneSchema()},{"steps",integer(0,600)},{"image",flag()}}),
        [&](const Json& a) {
            if (a.contains("path")==a.contains("scene")) throw std::invalid_argument("Specify path or scene");
            auto data=a.contains("path")?readScene(project.read(a.at("path"),".beprefab")):a.at("scene");
            return preview(decode(data),a.value("steps",0),a.value("image",true));
        });
    if (project.readOnly()) return;
    add(tools,"scene_write","Create or fully replace a prefab. Metres, local XYZ, unit XYZW, parents before children, "
        "zero-based indices. Root bodies only (-1 none, 0 fixed, 1 driven, 2 free). Dry runs return the normalized scene.",
        Access::Write,writeSchema(".beprefab",{{"scene",sceneSchema()}},{"scene"}),[&](const Json& a) {
            auto old=project.checkout(a,".beprefab");
            return saveScene(project,old,a.at("scene"),a.value("dryRun",false));
        });
    auto fields=partFields();
    fields.update(surfaceFields());
    auto edit=object({{"part",integer(0,255)},{"material",integer(0,63)},{"set",object(fields)}},{"set"});
    add(tools,"scene_patch","Change fields in place. Each update selects either a part or material index. "
        "All updates are validated and saved together. Dry runs return the normalized scene.",
        Access::Write,writeSchema(".beprefab",{{"updates",array(edit,128,1)}},{"updates"}),[&](const Json& a) {
            auto old=project.checkout(a,".beprefab");
            auto data=readScene(old);
            for (auto& update:a.at("updates")) {
                bool part=update.contains("part");
                if (part==update.contains("material") || update.at("set").empty())
                    throw std::invalid_argument("Choose one part or material and provide fields to set");
                size_t index=update.at(part?"part":"material");
                data.at(part?"parts":"materials").at(index).update(update.at("set"));
            }
            validate(data,sceneSchema(),"scene");
            return saveScene(project,old,data,a.value("dryRun",false));
        });
}
} // namespace be::mcp
