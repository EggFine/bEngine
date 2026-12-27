#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace be::play {
struct Signal { std::string name; double value{}; };
using Variables=std::map<std::string,double>;
// A line-oriented numeric event language. No filesystem, recursion or jumps
// back into the program. Native modules are explicitly trusted local code.
class Logic {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    explicit Logic(std::filesystem::path script={},std::filesystem::path trustedPlugin={});
    ~Logic();
    bool poll(); // True only on a new, successfully installed revision.
    void compile(std::string_view); // Also works with packed / in-memory scripts.
    std::vector<Signal> dispatch(std::string event,double value=0);
    const Variables& variables() const;
    void restore(Variables);
    double get(const std::string& name,double fallback=0) const;
    const std::string& error() const;
    size_t revision() const;
};
} // namespace be::play
