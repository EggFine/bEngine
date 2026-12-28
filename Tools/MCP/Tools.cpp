#include "Tools.hpp"
#include "Runtime/Logic.hpp"
#include <algorithm>
#include <cmath>

namespace be::mcp {
Json object(Json properties, std::vector<std::string> required) {
    return {{"type","object"},{"properties",properties.is_null()?Json::object():properties},
            {"required",required},{"additionalProperties",false}};
}
Json array(Json items, int maximum, int minimum) {
    return {{"type","array"},{"items",items},{"minItems",minimum},{"maxItems",maximum}};
}
Json number(double minimum, double maximum) {
    return {{"type","number"},{"minimum",minimum},{"maximum",maximum}};
}
Json integer(int minimum, int maximum) {
    return {{"type","integer"},{"minimum",minimum},{"maximum",maximum}};
}
Json string(size_t length, std::string description) {
    return {{"type","string"},{"maxLength",length},{"description",description}};
}
Json flag() { return {{"type","boolean"}}; }
Json path(std::string extension) {
    return string(240,"Project-relative "+extension+" file using / and existing directories");
}
Json writeSchema(std::string extension, Json properties, std::vector<std::string> required) {
    properties["path"]=path(extension);
    properties["expectedRevision"]=string(64,"Revision from the latest read or 'new' to create");
    properties["dryRun"]={{"type","boolean"},{"description","Validate only, without saving (default false)"}};
    required.insert(required.end(),{"path","expectedRevision"});
    return object(properties,required);
}

// Check the same bounded JSON Schema subset that we advertise to clients.
void validate(const Json& input, const Json& schema, const std::string& location) {
    auto require=[&](bool ok,const std::string& what) {
        if (!ok) throw std::invalid_argument(location+": "+what);
    };
    const auto& type=schema.at("type");
    if (type=="object") {
        require(input.is_object(),"expected object");
        for (auto& item:schema.at("required")) {
            const auto& key=item.get_ref<const std::string&>();
            require(input.contains(key),"missing "+key);
        }
        const auto& props=schema.at("properties");
        for (auto& [key,value]:input.items()) {
            require(props.contains(key),"unknown field "+key.substr(0,80));
            validate(value,props.at(key),location+"."+key);
        }
    } else if (type=="array") {
        require(input.is_array() && input.size()>=schema.at("minItems").get<size_t>() &&
                input.size()<=schema.at("maxItems").get<size_t>(),"invalid array length");
        for (size_t i=0;i<input.size();++i)
            validate(input.at(i),schema.at("items"),location+"["+std::to_string(i)+"]");
    } else if (type=="string") {
        require(input.is_string(),"expected string");
        auto& s=input.get_ref<const std::string&>();
        require(s.size()<=schema.at("maxLength").get<size_t>() && s.find('\0')==s.npos,
                "string exceeds byte limit or contains NUL");
        if (schema.contains("enum")) {
            auto& values=schema.at("enum");
            require(std::find(values.begin(),values.end(),input)!=values.end(),"unsupported value");
        }
    } else if (type=="boolean") require(input.is_boolean(),"expected boolean");
    else {
        require(type=="integer"?input.is_number_integer():input.is_number(),"expected "+type.get<std::string>());
        auto n=input.get<double>();
        require(std::isfinite(n) && n>=schema.at("minimum").get<double>() &&
                n<=schema.at("maximum").get<double>(),"number out of range");
    }
}

void add(Catalog& catalog, std::string name, std::string description, Access access, Json schema, Handler run) {
    Json annotations={{"readOnlyHint",access==Access::Read},{"destructiveHint",access==Access::Write},
                      {"openWorldHint",false},{"idempotentHint",access==Access::Read}};
    catalog.emplace(name,Tool{{{"name",name},{"description",description},{"inputSchema",std::move(schema)},
                              {"annotations",annotations}},std::move(run)});
}

namespace {
Json exercise(const std::string& source,const Json& args) {
    play::Logic logic;
    logic.compile(source);
    Json signals=Json::array();
    size_t step=0;
    for (auto& e:args.value("events",Json::array())) {
        for (auto& s:logic.dispatch(e.at("name"),e.value("value",0.))) {
            if (signals.size()>=512) throw std::runtime_error("More than 512 signals. Use fewer events.");
            signals.push_back({{"eventIndex",step},{"name",s.name},{"value",s.value}});
        }
        ++step;
    }
    for (auto& check:args.value("expect",Json::array())) {
        auto name=check.at("name").get<std::string>();
        auto value=check.at("value").get<double>();
        if (!logic.variables().contains(name) || std::abs(logic.get(name)-value)>1e-8)
            throw std::runtime_error("Expectation failed for "+name+" (expected "+check.at("value").dump()+
                                     ", got "+(logic.variables().contains(name)?Json(logic.get(name)).dump():"unset")+")");
    }
    return {{"eventCount",step},{"variables",logic.variables()},{"signals",signals}};
}
}

Catalog catalog(Project& project) {
    Catalog tools;
    add(tools,"project_inspect","List editable prefabs and scripts, project limits and write access.",
        Access::Read,object({}),[&](const Json&){return project.inspect();});
    add(tools,"logic_read","Read .be source and revision, including scripts with syntax errors.",
        Access::Read,object({{"path",path(".be")}},{"path"}),[&](const Json& a) {
            auto d=project.read(a.at("path"),".be");
            return Json{{"source",d.bytes},{"revision",d.revision},{"path",d.path}};
        });
    auto source=string(256*1024,"Numeric bEngine event script, never native code");
    auto pair=object({{"name",string(64)},{"value",number(-1e12,1e12)}},{"name","value"});
    Json tests={{"events",array(pair,128)},{"expect",array(pair,128)},{"source",source}};
    auto trial=tests;
    trial["path"]=path(".be");
    add(tools,"logic_test","Compile exactly one of path or source. Replay events from empty state, assert final variables.",
        Access::Read,object(trial),[&](const Json& a) {
            if (a.contains("path")==a.contains("source")) throw std::invalid_argument("Specify path or source");
            if (a.contains("source")) return exercise(a.at("source"),a);
            auto d=project.read(a.at("path"),".be");
            auto out=exercise(d.bytes,a);
            out["revision"]=d.revision;
            return out;
        });
    if (!project.readOnly()) {
        add(tools,"logic_write","Compile, run events and check expectations before saving a complete .be script.",
            Access::Write,writeSchema(".be",tests,{"source"}),[&](const Json& a) {
                auto old=project.checkout(a,".be");
                const auto& text=a.at("source").get_ref<const std::string&>();
                auto out=exercise(text,a);
                out.update(project.save(old,text,a.value("dryRun",false)));
                return out;
            });
        add(tools,"project_undo","Undo the last matching write for this file in this session. Undo of creation deletes it.",
            Access::Write,object({{"path",path(".be or .beprefab")},{"expectedRevision",string(64)}},
                                 {"path","expectedRevision"}),[&](const Json& a){return project.undo(a);});
    }
    addSceneTools(tools,project);
    addTownTools(tools,project);
    addWallTools(tools);
    addPlayerTools(tools,project);
    return tools;
}
} // namespace be::mcp
