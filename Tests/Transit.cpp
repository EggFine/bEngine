#include "Navigation/Graph.hpp"
#include "Scene/Transit.hpp"
#include "Network/Decision.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool ok) {
    if (!ok) throw std::runtime_error("Transit assertion failed");
}
} // namespace
int main() try {
    // Four-way junction with a branch, two platforms, a bridge and a pair of docks.
    be::nav::Graph map(8);
    for (int i = 0; i < 8; ++i) map.connect(i, (i + 1) % 8);
    const int fork = map.connect(1, 4, 2);
    const int train = map.connect(1, 5, 1, 2);
    map.connect(3, 7, 1, 4);
    check(map.connected(1) && !map.connected(2));
    check(map.shortest(1, 5)->edges.front() == train);
    check(map.shortest(1, 5, 1)->cost == 3);
    check(map.exact(1, 2) == std::vector<int>({3, 4, 6}));
    map.enable(train, false);
    map.setCost(fork, 5);
    check(map.shortest(1, 5)->cost == 4);
    map.enable(0, false);
    check(!map.connected() && !map.shortest(0, 2));
    bool blocked = false;
    try {
        map.connect(4, 3, 0);
    } catch (const std::invalid_argument&) {
        blocked = true;
    }
    check(blocked);
    const be::net::Decision decision{7, 3, 0, 45};
    check(decision.accepts(3, 7) && !decision.accepts(3, 6) && !decision.accepts(0, 7));
    check(!decision.expired(44) && decision.expired(45));

    using namespace be::scene;
    Curve line({0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {10, 0, 0});
    check(std::abs(line.progress(.5f).position.x - 5) < .02f);
    Curve bend({0, 0, 0}, {3, -4, 1}, {5, -4, 2}, {8, 0, 3});
    check(bend.progress(.5f).position.y < -2.9f && bend.progress(1).position.x == 8);
    check(std::abs(glm::length(bend.sample(3).direction) - 1) < .0001f);
    be::Mesh track;
    bend.ribbon(track, {1, .5f, 0}, .1f, .65f, .36f, -.17f);
    check(!track.indices.empty() && track.indices.size() % 3 == 0);
    for (auto i : track.indices) check(i < track.vertices.size());
    Stage scene;
    auto group = scene.add(nullptr, glm::mat4(1), root, glm::vec3(1), {}, 2);
    scene.add(&track, glm::mat4(1), group);
    check(scene.models(false, 1).empty() && scene.models(true, 2).size() == 1);
    Rig body;
    body.bone(-1);
    body.bone(0, {{1, 0, 0}});
    const JointPose keys[]{{{0, 2, 0}}, {{1, 0, 0}}};
    body.pose(keys, .5f);
    check(glm::distance(glm::vec3(body.world(1)[3]), {1, 1, 0}) < .001f);
    Labels labels({0, 0, 200, 200});
    check(labels.reserve({60, 60, 80, 30}));
    auto label = labels.place({100, 75}, {80, 30});
    check(label && label->y != 60);
    std::cout << "Directed routes, curves, ribbons, layers, joints, labels, decisions passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
