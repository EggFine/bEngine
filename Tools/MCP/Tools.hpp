#pragma once
#include <nlohmann/json.hpp>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>
#include <functional>
#include <map>
#include <optional>

namespace be::mcp {
using Json = nlohmann::json;
namespace fs = std::filesystem;

struct Document {
    std::string path, bytes, revision;
};
class Project {
    fs::path root_;
    bool readOnly_;
    // A bounded snapshot cache makes revision comparisons byte-exact.
    std::deque<Document> seen_;
    struct Change { Document before, after; };
    std::deque<Change> history_;
    uint64_t serial_{};
    std::string prefix_;
    fs::path resolve(const std::string& name, std::string_view extension) const;
    Document snapshot(const std::string& name, std::string bytes);
public:
    Project(fs::path root, bool readOnly);
    bool readOnly() const { return readOnly_; }
    Json inspect() const;
    Document read(const std::string& name, std::string_view extension);
    Document checkout(const Json& args, std::string_view extension);
    Json save(const Document& old, const std::string& bytes, bool dryRun);
    Json undo(const Json& args);
};

struct Result {
    Json data;
    std::string png;
    Result(Json value, std::string image = {}) : data(std::move(value)), png(std::move(image)) {}
};
using Handler = std::function<Result(const Json&)>;
struct Tool {
    Json schema;
    Handler run;
};
using Catalog = std::map<std::string, Tool>;
enum class Access { Read, Simulate, Write };
void add(Catalog&, std::string name, std::string description, Access, Json schema, Handler);
Json object(Json properties, std::vector<std::string> required = {});
Json array(Json items, int maximum, int minimum = 0);
Json number(double minimum, double maximum);
Json integer(int minimum, int maximum);
Json string(size_t length, std::string description = {});
Json flag();
Json path(std::string extension);
Json writeSchema(std::string extension, Json properties, std::vector<std::string> required);
void validate(const Json& input, const Json& schema, const std::string& location = "arguments");
Catalog catalog(Project& project);
void addSceneTools(Catalog&, Project&);
void addPlayerTools(Catalog&, Project&);
void addTownTools(Catalog&, Project&);
void addWallTools(Catalog&);
} // namespace be::mcp
