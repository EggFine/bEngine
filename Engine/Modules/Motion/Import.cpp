#include "Modules/Motion/Import.hpp"

#include <charconv>
#include <stdexcept>

namespace be::motion {
namespace {

struct Tokens {
    const char *at, *end;
    std::string_view next() {
        while (at < end && static_cast<unsigned char>(*at) <= ' ') ++at;
        const char* first = at;
        while (at < end && static_cast<unsigned char>(*at) > ' ') ++at;
        if (first == at) throw std::runtime_error("BVH ends early");
        return {first, size_t(at - first)};
    }
    float number() {
        const auto word = next();
        const char* first = word.data() + (word.front() == '+');
        float value = 0;
        const auto [stop, error] = std::from_chars(first, word.data() + word.size(), value);
        if (error != std::errc{} || stop != word.data() + word.size())
            throw std::runtime_error("BVH has a bad number: " + std::string(word));
        return value;
    }
    void expect(std::string_view word) {
        const auto found = next();
        if (found != word) throw std::runtime_error("BVH: expected " + std::string(word) + ", found " + std::string(found));
    }
};
struct Channel {
    int joint;
    char axis;
    bool rotation;
};

// Weighted average over neighbours in time, holding the ends.
template <class T, class Get> std::vector<T> smooth(size_t count, float sigma, Get get) {
    const int reach = int(std::ceil(sigma * 3));
    std::vector<T> out(count);
    for (int i = 0; i < int(count); ++i) {
        T sum{};
        float total = 0;
        for (int k = -reach; k <= reach; ++k) {
            const float w = sigma > 0 ? std::exp(-.5f * float(k * k) / (sigma * sigma)) : 1.f;
            sum += get(size_t(std::clamp(i + k, 0, int(count) - 1))) * w;
            total += w;
        }
        out[size_t(i)] = sum * (1 / total);
    }
    return out;
}
Vec3 restPosition(const Skeleton& s, int joint) {
    Vec3 at;
    for (; joint >= 0; joint = s.joints[size_t(joint)].parent) at += s.joints[size_t(joint)].offset;
    return at;
}
int required(const Skeleton& s, const std::string& name) {
    const int i = s.find(name);
    if (i < 0) throw std::runtime_error("Motion skeleton has no joint " + name);
    return i;
}

} // namespace

Recording readBvh(std::string_view text, float metres) {
    Tokens in{text.data(), text.data() + text.size()};
    Recording r;
    std::vector<Channel> channels;
    std::vector<int> open;
    in.expect("HIERARCHY");
    for (;;) {
        const auto word = in.next();
        if (word == "ROOT" || word == "JOINT") {
            if (r.skeleton.size() >= size_t(MaxJoints)) throw std::runtime_error("BVH has too many joints");
            if ((word == "ROOT") != r.skeleton.joints.empty()) throw std::runtime_error("BVH needs exactly one root");
            Joint j;
            j.name = in.next();
            j.parent = open.empty() ? -1 : open.back();
            r.skeleton.joints.push_back(std::move(j));
            in.expect("{");
            open.push_back(int(r.skeleton.size()) - 1);
        } else if (word == "End") {
            in.expect("Site");
            in.expect("{");
            in.expect("OFFSET");
            if (open.empty() || r.skeleton.size() >= size_t(MaxJoints)) throw std::runtime_error("BVH has a misplaced end");
            Joint j;
            j.name = r.skeleton.joints[size_t(open.back())].name + "End";
            j.parent = open.back();
            j.offset.x = in.number();
            j.offset.y = in.number();
            j.offset.z = in.number();
            j.offset *= metres;
            r.skeleton.joints.push_back(std::move(j));
            in.expect("}");
        } else if (word == "OFFSET") {
            if (open.empty()) throw std::runtime_error("BVH offset outside a joint");
            Vec3 v;
            v.x = in.number();
            v.y = in.number();
            v.z = in.number();
            r.skeleton.joints[size_t(open.back())].offset = v * metres;
        } else if (word == "CHANNELS") {
            if (open.empty()) throw std::runtime_error("BVH channels outside a joint");
            const int n = int(in.number());
            for (int i = 0; i < n; ++i) {
                const auto name = in.next();
                if (name.size() < 9) throw std::runtime_error("BVH has an unknown channel");
                channels.push_back({open.back(), name.front(), name.substr(1) == "rotation"});
            }
        } else if (word == "}") {
            if (open.empty()) throw std::runtime_error("BVH braces do not match");
            open.pop_back();
        } else if (word == "MOTION") {
            break;
        } else {
            throw std::runtime_error("BVH has an unknown word: " + std::string(word));
        }
    }
    if (!open.empty() || r.skeleton.joints.empty()) throw std::runtime_error("BVH braces do not match");
    in.expect("Frames:");
    const int frames = int(in.number());
    in.expect("Frame");
    in.expect("Time:");
    const float step = in.number();
    if (frames < 1 || step <= 0) throw std::runtime_error("BVH has no frames");
    r.rate = 1 / step;
    r.poses.resize(size_t(frames));
    for (auto& pose : r.poses) {
        for (const auto& c : channels) {
            const float v = in.number();
            const int axis = c.axis - 'X';
            if (axis < 0 || axis > 2) throw std::runtime_error("BVH has an unknown channel");
            if (c.rotation) {
                Vec3 unit;
                (&unit.x)[axis] = 1;
                auto& q = pose.rotation[size_t(c.joint)];
                q = q * axisAngle(unit, v * Pi / 180);
            } else if (c.joint == 0) {
                (&pose.pelvis.x)[axis] = v * metres;
            }
        }
        for (size_t j = 0; j < r.skeleton.size(); ++j) pose.rotation[j] = normalize(pose.rotation[j]);
    }
    return r;
}

Quat averageTurn(const Recording& recording, std::string_view joint, float begin, float end) {
    const auto& skeleton = recording.skeleton;
    std::vector<int> chain;
    for (int j = required(skeleton, std::string(joint)); j >= 0; j = skeleton.joints[size_t(j)].parent) chain.push_back(j);
    Quat sum{0, 0, 0, 0}, first;
    const size_t low = size_t(std::max(0.f, begin * recording.rate));
    const size_t high = std::min(recording.poses.size(), size_t(std::max(0.f, end * recording.rate)) + 1);
    for (size_t i = low; i < high; ++i) {
        const auto& pose = recording.poses[i];
        const Vec3 ahead = rotate(pose.rotation[0], {0, 0, 1});
        Quat q = yawRotation(-yawOf(normalize(Vec3{ahead.x, 0, ahead.z}, {0, 0, 1})));
        for (size_t k = chain.size(); k-- > 0;) q = q * pose.rotation[size_t(chain[k])];
        if (i == low) first = q;
        // A rotation and its negative are the same: keep to one side when adding up.
        const float side = q.x * first.x + q.y * first.y + q.z * first.z + q.w * first.w < 0 ? -1.f : 1.f;
        sum = {sum.x + q.x * side, sum.y + q.y * side, sum.z + q.z * side, sum.w + q.w * side};
    }
    if (low >= high) throw std::runtime_error("No frames to average in the recording");
    return normalize(sum);
}

Retarget::Retarget(const Skeleton& source, const Skeleton& target, std::span<const BonePair> pairs)
    : from(source), to(target), links(target.size()) {
    // Leg length: the longest drop from the pelvis to any driven joint, in both rest poses.
    float legFrom = 0, legTo = 0;
    for (const auto& pair : pairs) {
        const int t = required(to, pair.target), s = required(from, pair.source);
        auto& link = links[size_t(t)];
        link.source = s;
        if (!pair.aim.empty()) {
            const Vec3 own = restPosition(to, required(to, pair.aim)) - restPosition(to, t);
            const Vec3 theirs = restPosition(from, required(from, pair.sourceAim)) - restPosition(from, s);
            link.align = between(own, theirs);
            // Roll about the limb until the side axes agree.
            const Vec3 along = normalize(theirs);
            const auto across = [&](Vec3 v) { return v - along * dot(v, along); };
            const Vec3 mine = across(rotate(link.align, pair.side)), goal = across(pair.sourceSide);
            if (length(mine) > .1f && length(goal) > .1f) {
                const float roll = std::atan2(dot(cross(mine, goal), along), dot(mine, goal));
                link.align = axisAngle(along, roll) * link.align;
            }
        }
        link.align = inverse(pair.stance) * link.align;
        const float drop = restPosition(from, 0).y - restPosition(from, s).y;
        if (drop > legFrom) {
            legFrom = drop;
            legTo = restPosition(to, 0).y - restPosition(to, t).y;
        }
    }
    if (links.empty() || links[0].source < 0) throw std::runtime_error("The pelvis needs a source joint");
    if (legFrom > 0 && legTo > 0) ratio = legTo / legFrom;
}

Pose Retarget::apply(const Pose& source) const {
    std::array<Quat, MaxJoints> global, own;
    for (size_t j = 0; j < from.size(); ++j) {
        const int p = from.joints[j].parent;
        global[j] = p < 0 ? source.rotation[j] : global[size_t(p)] * source.rotation[j];
    }
    Pose out;
    out.pelvis = source.pelvis * ratio;
    for (size_t j = 0; j < to.size(); ++j) {
        const int p = to.joints[j].parent;
        const Quat parent = p < 0 ? Quat{} : own[size_t(p)];
        own[j] = links[j].source < 0 ? parent : global[size_t(links[j].source)] * links[j].align;
        out.rotation[j] = normalize(inverse(parent) * own[j]);
    }
    return out;
}

std::vector<Frame> convert(const Recording& recording, const Skeleton& target, const Retarget& retarget,
                           const ConvertSettings& settings) {
    // Resampled first, so that every later step works at the stored rate.
    const float last = float(recording.poses.size() - 1) / recording.rate;
    const float begin = std::clamp(settings.begin, 0.f, last), end = std::clamp(settings.end, begin, last);
    const size_t count = size_t((end - begin) * settings.rate + 1e-3f) + 1;
    const Quat turn = yawRotation(settings.turn);
    std::vector<int> partner(target.size());
    for (size_t j = 0; j < target.size(); ++j) {
        auto name = target.joints[j].name;
        partner[j] = int(j);
        if (name.ends_with("_l") || name.ends_with("_r")) {
            name.back() = name.back() == 'l' ? 'r' : 'l';
            if (const int other = target.find(name); other >= 0) partner[j] = other;
        }
    }
    std::vector<Frame> frames(count);
    std::vector<Placement> placed(count);
    for (size_t i = 0; i < count; ++i) {
        const float at = (begin + float(i) / settings.rate) * recording.rate;
        const size_t low = std::min(size_t(at), recording.poses.size() - 1);
        const size_t high = std::min(low + 1, recording.poses.size() - 1);
        const auto &a = recording.poses[low], &b = recording.poses[high];
        Pose mid;
        mid.pelvis = lerp(a.pelvis, b.pelvis, at - float(low));
        for (size_t j = 0; j < recording.skeleton.size(); ++j)
            mid.rotation[j] = blend(a.rotation[j], b.rotation[j], at - float(low));
        Pose pose = retarget.apply(mid);
        pose.pelvis = rotate(turn, pose.pelvis);
        pose.rotation[0] = turn * pose.rotation[0];
        if (settings.mirror) {
            // Reflected in the plane x = 0: rotations about y and z turn the other way.
            Pose other = pose;
            other.pelvis.x = -pose.pelvis.x;
            for (size_t j = 0; j < target.size(); ++j) {
                const Quat q = pose.rotation[size_t(partner[j])];
                other.rotation[j] = {q.x, -q.y, -q.z, q.w};
            }
            pose = other;
        }
        frames[i].pose = pose;
        place(target, pose, placed[i]);
    }

    // The ground lies under the low end of the feet's heights. A percentile
    // rather than the minimum, so one noisy frame does not lift the body.
    const int feet[2][2]{{required(target, settings.leftFoot), required(target, settings.leftToe)},
                         {required(target, settings.rightFoot), required(target, settings.rightToe)}};
    std::vector<float> heights;
    for (const auto& side : feet)
        for (const auto& p : placed) heights.push_back(p.position[size_t(side[1])].y);
    auto low = heights.begin() + std::ptrdiff_t(heights.size() / 20);
    std::nth_element(heights.begin(), low, heights.end());
    const float floor = *low - restPosition(target, feet[0][1]).y;
    for (size_t i = 0; i < count; ++i) {
        frames[i].pose.pelvis.y -= floor;
        for (auto& p : placed[i].position) p.y -= floor;
    }

    // A foot stands while its ball is slow and near the ground.
    for (int side = 0; side < 2; ++side) {
        const auto toe = size_t(feet[side][1]);
        const float rest = restPosition(target, int(toe)).y;
        std::vector<uint8_t> stands(count);
        for (size_t i = 0; i < count; ++i) {
            const size_t before = i ? i - 1 : 0, after = std::min(i + 1, count - 1);
            const Vec3 v = (placed[after].position[toe] - placed[before].position[toe]) *
                           (settings.rate / float(std::max<size_t>(1, after - before)));
            stands[i] = length(v) < settings.contactSpeed && placed[i].position[toe].y - rest < settings.contactHeight;
        }
        // Majority of five neighbours, which drops single-frame flickers.
        for (size_t i = 0; i < count; ++i) {
            int votes = 0;
            for (int k = -2; k <= 2; ++k) votes += stands[size_t(std::clamp(int(i) + k, 0, int(count) - 1))];
            if (votes >= 3) frames[i].contacts |= uint8_t(side ? RightFoot : LeftFoot);
        }
    }

    // The path on the ground: the smoothed point under the pelvis, and the
    // smoothed direction it faces. What is left stays in the pose as sway.
    const float sigma = settings.smoothing * settings.rate;
    const auto path = smooth<Vec3>(count, sigma, [&](size_t i) { return frames[i].pose.pelvis; });
    const auto facing = smooth<Vec3>(count, sigma, [&](size_t i) {
        Vec3 f = rotate(frames[i].pose.rotation[0], {0, 0, 1});
        f.y = 0;
        return normalize(f, {0, 0, 1});
    });
    for (size_t i = 0; i < count; ++i) {
        auto& f = frames[i];
        f.root = {path[i].x, path[i].z, yawOf(facing[i])};
        const Vec3 local = f.root.toLocal(f.pose.pelvis);
        f.pose.pelvis = {local.x, f.pose.pelvis.y, local.z};
        f.pose.rotation[0] = normalize(yawRotation(-f.root.yaw) * f.pose.rotation[0]);
    }
    return frames;
}

} // namespace be::motion
