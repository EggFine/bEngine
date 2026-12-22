#include "Modules/Motion/Adjust.hpp"
#include "Modules/Motion/Import.hpp"
#include "Modules/Motion/Match.hpp"

#include <chrono>
#include <cstdio>
#include <format>
#include <functional>
#include <stdexcept>

// Everything runs on made-up recordings: a stick figure whose feet are placed
// first and whose legs follow, written as BVH text and imported like a capture.
using namespace be::motion;

namespace {

int failures = 0;
void check(bool ok, const char* what) {
    if (ok) return;
    ++failures;
    std::printf("FAILED: %s\n", what);
}
bool throws(const std::function<void()>& f) {
    try {
        f();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}
float angleBetween(Quat a, Quat b) { return length(toVector(a * inverse(b))); }

constexpr float Hip = .92f, Thigh = .44f, Shin = .42f, Ankle = .06f;
struct Gait {
    float speed = 1.3f, step = 1; // Metres per second, and seconds for a full stride.
    float turn = 0;                  // Radians per second.
    float seconds = 8;
    float sway = .02f;
};

// Centimetres, T-pose, 60 frames per second, channels in the usual Y X Z order.
std::string figure(const Gait& g) {
    std::string out = "HIERARCHY\nROOT Hips\n{\nOFFSET 0 92 0\nCHANNELS 6 Xposition Yposition Zposition Yrotation Xrotation Zrotation\n";
    const auto joint = [&](const char* name, float x, float y, float z) {
        out += std::format("JOINT {}\n{{\nOFFSET {} {} {}\nCHANNELS 3 Yrotation Xrotation Zrotation\n", name, x, y, z);
    };
    const auto end = [&](float x, float y, float z) { out += std::format("End Site\n{{\nOFFSET {} {} {}\n}}\n", x, y, z); };
    joint("Chest", 0, 20, 0);
    joint("Head", 0, 35, 0);
    end(0, 20, 0);
    out += "}\n";
    for (const char* side : {"Left", "Right"}) {
        const float s = side[0] == 'L' ? 1.f : -1.f;
        joint(std::format("{}Shoulder", side).c_str(), s * 18, 28, 0);
        joint(std::format("{}Elbow", side).c_str(), s * 28, 0, 0);
        joint(std::format("{}Wrist", side).c_str(), s * 25, 0, 0);
        end(s * 10, 0, 0);
        out += "}\n}\n}\n";
    }
    out += "}\n";
    for (const char* side : {"Left", "Right"}) {
        const float s = side[0] == 'L' ? 1.f : -1.f;
        joint(std::format("{}Hip", side).c_str(), s * 9, 0, 0);
        joint(std::format("{}Knee", side).c_str(), 0, -Thigh * 100, 0);
        joint(std::format("{}Ankle", side).c_str(), 0, -Shin * 100, 0);
        joint(std::format("{}Toe", side).c_str(), 0, -4, 13);
        end(0, 0, 5);
        out += "}\n}\n}\n}\n";
    }
    out += "}\n";
    const int frames = int(g.seconds * 60) + 1;
    out += std::format("MOTION\nFrames: {}\nFrame Time: 0.0166667\n", frames);
    const float deg = 180 / Pi;
    float x = 0, z = 0;
    for (int i = 0; i < frames; ++i) {
        const float t = float(i) / 60, yaw = g.turn * t, phase = t / g.step;
        const float height = Hip - .1f + g.sway * .5f * std::cos(4 * Pi * phase);
        out += std::format("{} {} {} {} 0 0 ", x * 100, height * 100, z * 100, yaw * deg);
        x += std::sin(yaw) * g.speed / 60;
        z += std::cos(yaw) * g.speed / 60;
        const float swing = .5f * std::min(1.f, g.speed) * std::sin(2 * Pi * phase);
        out += std::format("{} 0 0  0 0 0  ", 5 * std::sin(2 * Pi * phase)); // Chest, head.
        for (float s : {1.f, -1.f}) // Arms down from the T-pose, swinging against the legs.
            out += std::format("0 {} {}  {} 0 0  0 0 0  ", s * swing * deg * .8f, -s * 75, -s * 15);
        for (float s : {1.f, -1.f}) {
            // The foot moves back under the body at the walking speed, then swings forward.
            const float u = phase + (s < 0 ? .5f : 0.f), w = u - std::floor(u);
            const float stride = g.speed * g.step * .6f;
            float along, lift = 0;
            if (w < .6f) along = stride * (.5f - w / .6f);
            else {
                const float v = (w - .6f) / .4f;
                along = stride * (smoothstep(0, 1, v) - .5f);
                lift = .1f * std::sin(Pi * v) * std::min(1.f, g.speed);
            }
            const float drop = height - Ankle - lift, reach = std::min(std::sqrt(along * along + drop * drop), Thigh + Shin - .001f);
            const float bend = std::acos(std::clamp((Thigh * Thigh + Shin * Shin - reach * reach) / (2 * Thigh * Shin), -1.f, 1.f));
            const float knee = Pi - bend;
            const float inner = std::acos(std::clamp((Thigh * Thigh + reach * reach - Shin * Shin) / (2 * Thigh * reach), -1.f, 1.f));
            const float hip = -std::atan2(along, drop) - inner;
            out += std::format("0 {} 0  0 {} 0  0 {} 0  0 0 0  ", hip * deg, knee * deg, -(hip + knee) * deg);
        }
        out += '\n';
    }
    return out;
}

// A target in a relaxed A-pose with different proportions and an unrecorded finger.
Skeleton target() {
    Skeleton s;
    const auto add = [&](const char* name, const char* parent, Vec3 offset) { s.joints.push_back({name, s.find(parent), offset}); };
    add("pelvis", "", {0, 1.f, 0});
    add("spine", "pelvis", {0, .22f, 0});
    add("head", "spine", {0, .38f, 0});
    for (const char* side : {"_l", "_r"}) {
        const float d = side[1] == 'l' ? 1.f : -1.f;
        const auto n = [&](const char* base) { return std::string(base) + side; };
        add(n("arm").c_str(), "spine", {d * .19f, .3f, 0});
        add(n("elbow").c_str(), n("arm").c_str(), {d * .2f, -.2f, 0});
        add(n("hand").c_str(), n("elbow").c_str(), {d * .18f, -.18f, 0});
        add(n("finger").c_str(), n("hand").c_str(), {d * .06f, -.06f, 0});
        add(n("thigh").c_str(), "pelvis", {d * .1f, -.02f, 0});
        add(n("calf").c_str(), n("thigh").c_str(), {0, -.47f, 0});
        add(n("foot").c_str(), n("calf").c_str(), {0, -.43f, 0});
        add(n("ball").c_str(), n("foot").c_str(), {0, -.05f, .13f});
    }
    return s;
}
std::vector<BonePair> pairs() {
    std::vector<BonePair> p{{"pelvis", "Hips", "", "", {}, {}}, {"spine", "Chest", "", "", {}, {}}, {"head", "Head", "", "", {}, {}}};
    for (bool left : {true, false}) {
        const std::string t = left ? "_l" : "_r", s = left ? "Left" : "Right";
        p.push_back({"arm" + t, s + "Shoulder", "elbow" + t, s + "Elbow", {}, {}});
        p.push_back({"elbow" + t, s + "Elbow", "hand" + t, s + "Wrist", {}, {}});
        p.push_back({"hand" + t, s + "Wrist", "finger" + t, s + "WristEnd", {0, 0, 1}, {0, 0, 1}});
        p.push_back({"thigh" + t, s + "Hip", "calf" + t, s + "Knee", {}, {}});
        p.push_back({"calf" + t, s + "Knee", "foot" + t, s + "Ankle", {}, {}});
        p.push_back({"foot" + t, s + "Ankle", "", "", {}, {}});
        p.push_back({"ball" + t, s + "Toe", "", "", {}, {}});
    }
    return p;
}
ConvertSettings settings() {
    ConvertSettings c;
    c.leftFoot = "foot_l";
    c.rightFoot = "foot_r";
    c.leftToe = "ball_l";
    c.rightToe = "ball_r";
    return c;
}
std::vector<Frame> import(const Gait& g, bool mirror = false) {
    const auto recording = readBvh(figure(g), .01f);
    auto c = settings();
    c.mirror = mirror;
    const auto to = target();
    return convert(recording, to, Retarget(recording.skeleton, to, pairs()), c);
}
enum Tags : uint32_t { Idle = 1, Walk = 2, Run = 4 };

void testMath() {
    const Quat a = axisAngle(normalize(Vec3{1, 2, -1}), .7f), b = axisAngle({0, 0, 1}, -1.1f);
    const Vec3 v{.3f, -.4f, 1.2f};
    check(length(rotate(a * b, v) - rotate(a, rotate(b, v))) < 1e-5f, "Quaternion product order");
    check(angleBetween(fromVector(toVector(a)), a) < 1e-4f, "Rotation vector round trip");
    check(length(rotate(between({0, 1, 0}, v), {0, 1, 0}) - normalize(v)) < 1e-5f, "Shortest rotation");
    check(std::abs(yawOf(rotate(yawRotation(.8f), {0, 0, 1})) - .8f) < 1e-5f, "Yaw convention");
    // Many small steps decay like one large step.
    float x = 1, vx = 3, y = 1, vy = 3;
    decay(x, vx, .1f, .2f);
    for (int i = 0; i < 20; ++i) decay(y, vy, .1f, .01f);
    check(std::abs(x - y) < 1e-4f && std::abs(vx - vy) < 1e-3f, "Decay depends on the time step");
}

void testImport() {
    const auto frames = import({});
    const auto body = target();
    // Real speed scaled by leg length, a level path, and no drift to the side.
    const auto &a = frames[60], &b = frames[180];
    const float speed = (b.root.z - a.root.z) / 4, ratio = .97f / .90f;
    check(std::abs(speed - 1.3f * ratio) < .03f, "Walking speed after retargeting");
    check(std::abs(b.root.x) < .02f && std::abs(b.root.yaw) < .02f, "A straight walk drifts");
    Placement p;
    {
        // The recording's rest pose stretches the arms out, palms down and thumbs ahead.
        const auto recording = readBvh(figure({.seconds = 1}), .01f);
        const auto still = Retarget(recording.skeleton, body, pairs()).apply({});
        place(body, still, p);
        const auto at = [&](const char* name) { return p.position[size_t(body.find(name))]; };
        const Vec3 arm = normalize(at("hand_l") - at("arm_l")), finger = normalize(at("finger_r") - at("hand_r"));
        check(arm.x > .999f && finger.x < -.999f, "The A-pose does not open to the recording's T-pose");
        check(rotate(p.rotation[size_t(body.find("hand_l"))], {0, 0, 1}).z > .999f, "The hand rolls");
    }
    {
        // Someone whose back is always bent looks upright once that is known to be how they stand.
        auto recording = readBvh(figure({.seconds = 1}), .01f);
        Pose still;
        still.rotation[0] = yawRotation(.9f);
        still.rotation[size_t(recording.skeleton.find("Chest"))] = axisAngle({1, 0, 0}, .3f);
        std::ranges::fill(recording.poses, still);
        auto links = pairs();
        for (auto& link : links)
            if (link.source == "Chest") link.stance = averageTurn(recording, "Chest", 0, 1);
        const auto spine = size_t(body.find("spine"));
        const auto turned = [&](std::span<const BonePair> with) {
            return angleBetween(Retarget(recording.skeleton, body, with).apply(still).rotation[spine], {});
        };
        check(turned(links) < 2e-3f && turned(pairs()) > .29f, "The way a person stands is not taken out");
    }
    place(body, a.pose, p);
    check(p.position[size_t(body.find("hand_l"))].y < p.position[size_t(body.find("elbow_l"))].y - .1f &&
              p.position[size_t(body.find("hand_l"))].x > .1f, "Arms from a T-pose recording do not hang");
    // Feet marked as standing keep still, and each stands more than half the time.
    int standing = 0, slips = 0;
    const auto ball = size_t(body.find("ball_l"));
    for (size_t i = 31; i + 30 < frames.size(); ++i) {
        if (!(frames[i].contacts & LeftFoot)) continue;
        ++standing;
        if (!(frames[i - 1].contacts & LeftFoot)) continue;
        Placement q;
        place(body, frames[i].pose, p);
        place(body, frames[i - 1].pose, q);
        const Vec3 move = frames[i].root.toWorld(p.position[ball]) - frames[i - 1].root.toWorld(q.position[ball]);
        slips += length(Vec3{move.x, 0, move.z}) > .012f;
    }
    const float share = float(standing) / float(frames.size() - 61);
    std::printf("Import: a foot stands %.0f%% of a walk, %d of %d frames slip\n", double(share * 100), slips, standing);
    check(share > .5f && share < .72f, "Contact share of a walk");
    check(slips < standing / 20 + 1, "Standing feet slide in the import");

    // A mirrored left turn is a right turn.
    const auto left = import({.turn = .5f}), right = import({.turn = .5f}, true);
    check(left[150].root.yaw > 1.5f && std::abs(left[150].root.yaw + right[150].root.yaw) < .05f, "Mirrored turn");

    check(throws([] { readBvh("HIERARCHY\nROOT a\n{\nOFFSET 0 0 0\n", 1); }), "A cut BVH was accepted");
    check(throws([] { readBvh("nonsense", 1); }), "Nonsense was accepted as BVH");
    const auto text = figure({.seconds = 1});
    check(throws([&] { readBvh(std::string_view(text).substr(0, text.size() - 40), 1); }), "A BVH with missing numbers was accepted");
}

Library sampleLibrary() {
    Library library(target(), 30);
    library.add("idle", import({.speed = 0, .step = 3, .sway = .01f}), Idle);
    library.add("walk", import({}), Walk);
    library.add("walk left", import({.turn = 1}), Walk);
    library.add("walk right", import({.turn = -1}), Walk);
    library.add("walk slow", import({.speed = .8f, .step = 1.3f}), Walk);
    library.add("run", import({.speed = 2, .step = .62f}), Run);
    library.pack();
    return library;
}

void testLibrary() {
    const auto frames = import({});
    Library made(target(), 30);
    made.add("walk", frames, Walk);
    made.add("again", frames, Walk, true);
    made.pack();
    const auto library = Library::parse(made.bytes());
    check(library.bytes() == made.bytes() && library.clips().size() == 2 && library.clips()[1].loop, "Library round trip");
    check(library.animatedJoints() < int(library.skeleton().size()), "Unrecorded joints take space");
    float worst = 0;
    for (uint32_t i = 0; i < library.clips()[0].count; ++i) {
        const auto f = library.frame(i);
        for (size_t j = 0; j < library.skeleton().size(); ++j)
            worst = std::max(worst, angleBetween(f.pose.rotation[j], frames[i].pose.rotation[j]));
    }
    check(worst < .0006f, "Packed rotations are inaccurate");
    // The palette moves rest-pose points to where the joints are.
    std::vector<std::array<float, 12>> palette(library.skeleton().size());
    library.matrices(40, palette);
    Placement at;
    place(library.skeleton(), library.frame(40).pose, at);
    Vec3 rest;
    for (int j = library.skeleton().find("foot_r"); j >= 0; j = library.skeleton().joints[size_t(j)].parent)
        rest += library.skeleton().joints[size_t(j)].offset;
    const auto foot = size_t(library.skeleton().find("foot_r"));
    const auto& m = palette[foot];
    const Vec3 moved{m[0] * rest.x + m[1] * rest.y + m[2] * rest.z + m[3], m[4] * rest.x + m[5] * rest.y + m[6] * rest.z + m[7],
                     m[8] * rest.x + m[9] * rest.y + m[10] * rest.z + m[11]};
    check(length(moved - at.position[foot]) < 1e-4f, "Matrix palette");
    check(throws([&] { Library::parse(std::string_view(made.bytes()).substr(0, 900)); }), "A cut library was accepted");
    std::printf("Library: %zu bytes a frame for %d moving joints, worst rotation error %.4f degrees\n", library.frameBytes(),
                library.animatedJoints(), double(worst * 180 / Pi));
}

Path straight(Vec3 velocity) {
    Path p;
    p.velocity = velocity;
    for (size_t k = 0; k < size_t(PathPoints); ++k) p.position[k] = velocity * PathTimes[k];
    return p;
}

void testSearch() {
    const auto library = sampleLibrary();
    const auto& body = library.skeleton();
    const Database database(library, {body.find("ball_l"), body.find("ball_r")});
    // The boxes must never change the answer.
    int wrong = 0;
    double boxed = 0, plain = 0;
    uint32_t seed = 7;
    const auto random = [&] {
        seed = seed * 1664525 + 1013904223;
        return float(seed >> 8) / float(1 << 24);
    };
    constexpr int Trials = 400;
    for (int i = 0; i < Trials; ++i) {
        const auto from = uint32_t(random() * float(library.frames() - 1));
        const auto path = predict(database.velocity(from), {random() - .5f, 0, random() * 2.2f}, random() - .5f, .2f, .2f);
        const auto query = database.query(from, path);
        const uint32_t tags = 1 + uint32_t(random() * 6.9f);
        float a = 1e30f, b = 1e30f;
        const auto t0 = std::chrono::steady_clock::now();
        const bool travelling = i % 3 == 0;
        const int x = database.search(query, tags, a, travelling);
        const auto t1 = std::chrono::steady_clock::now();
        const int y = database.searchAll(query, tags, b, travelling);
        const auto t2 = std::chrono::steady_clock::now();
        boxed += std::chrono::duration<double, std::micro>(t1 - t0).count();
        plain += std::chrono::duration<double, std::micro>(t2 - t1).count();
        wrong += a != b || (x < 0) != (y < 0);
    }
    check(!wrong, "The accelerated search differs from the plain one");
    std::printf("Search over %u frames: %.1f us with boxes, %.1f us plain\n", library.frames(), boxed / Trials, plain / Trials);
}

// Plays a route and measures how smooth it is.
void testPlayer() {
    const auto library = sampleLibrary();
    const auto& body = library.skeleton();
    const Database database(library, {body.find("ball_l"), body.find("ball_r")});
    Player player;
    constexpr float dt = 1.f / 60;
    // How abruptly the recordings themselves move, for comparison.
    float own = 0;
    for (int c = 0; c < int(library.clips().size()); ++c)
        for (float t = 1; t < 7; t += dt)
            for (size_t j = 0; j < body.size(); ++j) {
                const Quat a = library.sample(c, t - dt).pose.rotation[j], b = library.sample(c, t).pose.rotation[j];
                const Quat d = library.sample(c, t + dt).pose.rotation[j];
                own = std::max(own, length(toVector(d * inverse(b)) - toVector(b * inverse(a))) / dt);
            }
    float worstTurn = 0, worstJerk = 0, cut = 0;
    Pose last, before;
    int inWalk = 0, inRun = 0, inIdle = 0;
    std::array<Vec3, MaxJoints> speed{};
    for (int i = 0; i < 60 * 14; ++i) {
        const float t = float(i) * dt;
        const uint32_t tags = t < 2 ? Idle : t < 6 ? Walk : t < 9 ? Run : t < 12 ? Walk : Idle;
        const float pace = tags == Idle ? 0 : tags == Walk ? 1.38f : 2.1f;
        const auto shownBefore = player.clip();
        const auto wasAt = player.frame();
        player.update(library, database, straight({0, 0, pace}), tags, pace, dt);
        if (shownBefore >= 0 && player.clip() != shownBefore)
            for (size_t j = 0; j < body.size(); ++j)
                cut = std::max(cut, angleBetween(library.frame(wasAt).pose.rotation[j], library.frame(player.frame()).pose.rotation[j]) / dt);
        const auto& pose = player.pose();
        if (i > 2)
            for (size_t j = 0; j < body.size(); ++j) {
                const Vec3 w = toVector(pose.rotation[j] * inverse(last.rotation[j])) * (1 / dt);
                worstTurn = std::max(worstTurn, length(w));
                worstJerk = std::max(worstJerk, length(w - speed[j]));
                speed[j] = w;
            }
        before = last;
        last = pose;
        const auto name = library.clips()[size_t(player.clip())].name;
        inIdle += t > 1 && t < 2 && name == "idle";
        inWalk += t > 3 && t < 6 && name.starts_with("walk");
        inRun += t > 7 && t < 9 && name == "run";
    }
    check(inIdle > 50 && inWalk > 170 && inRun > 110, "The player shows the wrong clips");
    std::printf("Route: %u jumps in 14 s, joints turn at most %.1f rad/s and change by %.1f rad/s a frame; the clips alone %.1f, plain cuts %.0f\n",
                player.jumps(), double(worstTurn), double(worstJerk), double(own), double(cut));
    check(worstJerk < own * 1.25f, "A transition pops");
    check(player.jumps() < 40, "The player keeps changing clips");

    // Asked to turn left, it picks the clip that turns left.
    Path left;
    left.velocity = {0, 0, 1.4f};
    for (size_t k = 0; k < size_t(PathPoints); ++k) {
        const float a = PathTimes[k];
        left.position[k] = Vec3{1 - std::cos(a), 0, std::sin(a)} * 1.4f;
        left.yaw[k] = a;
    }
    int turning = 0;
    for (int i = 0; i < 180; ++i) {
        player.update(library, database, left, Walk, 1.38f, dt);
        turning += i >= 60 && library.clips()[size_t(player.clip())].name == "walk left";
    }
    check(turning > 100, "The player does not follow a turning path");

    // Nothing here goes sideways or leads from standing into a walk. The legs
    // must still move when the character does, or the body is carried along.
    Player pushed;
    int carried = 0;
    for (int i = 0; i < 60 * 4; ++i) {
        const Vec3 velocity{i < 90 ? 0 : std::min(1.f, float(i - 90) / 12) * 1.9f, 0, 0};
        pushed.update(library, database, straight(velocity), Idle | Walk | Run, length(velocity), dt);
        carried += i > 120 && library.clips()[size_t(pushed.clip())].name == "idle";
    }
    check(carried == 0, "The body stands while the character moves");
}

void testAdjust() {
    Vec3 hand{.3f, .2f, .4f};
    const Vec3 elbow = bend({}, hand, .3f, .28f, {0, -1, 0});
    check(std::abs(length(elbow) - .3f) < 1e-4f && std::abs(length(hand - elbow) - .28f) < 1e-4f && elbow.y < .1f, "Two bone limb");
    Vec3 far{0, 0, 5};
    bend({}, far, .3f, .28f, {0, -1, 0});
    check(std::abs(far.z - .58f) < .001f, "A limb stretched beyond its length");

    // The body moves a fifth faster than the recording expects, so its feet
    // skate forward unless held.
    const auto frames = import({});
    const auto body = target();
    const auto ball = size_t(body.find("ball_l"));
    FootLock lock;
    constexpr float dt = 1.f / 60;
    float slid = 0, raw = 0, step = 0;
    int stands = 0;
    Vec3 was, wasRaw;
    bool stood = false;
    for (int i = 0; i < 6 * 60; ++i) {
        const auto& f = frames[size_t(30 + i / 2)];
        const auto& next = frames[size_t(31 + i / 2)];
        Placement p, q;
        place(body, f.pose, p);
        place(body, next.pose, q);
        Root root = i % 2 ? blend(f.root, next.root, .5f) : f.root;
        const Vec3 at = i % 2 ? lerp(p.position[ball], q.position[ball], .5f) : p.position[ball];
        root.z *= 1.2f;
        Vec3 recorded = root.toWorld(at);
        recorded.y = 0;
        const bool down = f.contacts & LeftFoot;
        const Vec3 shown = lock.update(recorded, down, dt);
        if (i) {
            step = std::max(step, length(shown - was));
            if (down && stood) {
                ++stands;
                slid += length(shown - was);
                raw += length(recorded - wasRaw);
            }
        }
        was = shown;
        wasRaw = recorded;
        stood = down;
    }
    slid /= float(stands) * dt;
    raw /= float(stands) * dt;
    std::printf("Foot lock: standing feet slide %.1f cm/s, %.1f without it; largest move %.1f cm a frame\n", double(slid * 100),
                double(raw * 100), double(step * 100));
    check(slid < raw * .25f && step < .12f, "Foot lock");
    // Standing all along while the recording drifts off, as in turning on the spot, it
    // takes a step now and then and rests in between.
    FootLock turning;
    was = {};
    int still = 0;
    float apart = 0;
    for (int i = 0; i < 600; ++i) {
        const Vec3 recorded{.2f * float(i) / 60, 0, 0};
        const Vec3 shown = turning.update(recorded, true, 1.f / 60);
        still += i > 0 && length(shown - was) < .0005f;
        apart = std::max(apart, length(shown - recorded));
        was = shown;
    }
    check(still > 330 && apart < .25f, "A foot that is pulled away steps and stands again");

    Turn turn;
    for (int i = 0; i < 120; ++i) turn.update(2, .9f, .15f, dt);
    check(std::abs(turn.angle - .9f) < .01f, "A turn passes its limit");
    check(rotate(lean({0, 0, 3}, 1, .3f), {0, 1, 0}).z > .2f, "Leaning the wrong way");
}

} // namespace

int main() {
    testMath();
    testImport();
    testLibrary();
    testSearch();
    testPlayer();
    testAdjust();
    std::puts(failures ? "Motion tests failed" : "Motion tests passed");
    return failures ? 1 : 0;
}
