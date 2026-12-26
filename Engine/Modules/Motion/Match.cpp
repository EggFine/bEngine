#include "Modules/Motion/Match.hpp"

#include <limits>

namespace be::motion {
namespace {

float squaredCost(const Feature& a, const Feature& b) {
    float sum = 0;
    for (size_t i = 0; i < FeatureCount; ++i) {
        const float d = a[i] - b[i];
        sum += d * d;
    }
    return sum;
}
void put(Feature& f, size_t at, Vec3 v) {
    f[at] = v.x;
    f[at + 1] = v.y;
    f[at + 2] = v.z;
}
// One root seen from another.
Root relative(Root from, Root to) {
    const Vec3 p = from.toLocal({to.x, 0, to.z});
    return {p.x, p.z, wrapAngle(to.yaw - from.yaw)};
}
Root compose(Root base, Root step) {
    const Vec3 p = base.toWorld({step.x, 0, step.z});
    return {p.x, p.z, base.yaw + step.yaw};
}

} // namespace

Path predict(Vec3 velocity, Vec3 wanted, float turn, float speedHalfLife, float turnHalfLife) {
    Path path;
    path.velocity = velocity;
    // Critically damped towards the wanted velocity, integrated in small steps.
    constexpr float step = 1.f / 60;
    Vec3 at, speed = velocity, pull;
    float heading = 0, spin = 0, t = 0;
    for (size_t i = 0; i < size_t(PathPoints); ++i) {
        for (; t < PathTimes[i] - step * .5f; t += step) {
            follow(speed, pull, wanted, speedHalfLife, step);
            follow(heading, spin, turn, turnHalfLife, step);
            at += speed * step;
        }
        path.position[i] = at;
        path.yaw[i] = heading;
    }
    return path;
}

Database::Database(const Library& library, std::array<int, 2> feet, const Weights& weights) {
    const auto& body = library.skeleton();
    const float rate = library.rate();
    const size_t total = library.frames();
    features.resize(total);
    speeds.resize(total);
    leads.resize(total);
    turns.resize(total);
    std::vector<Vec3> foot[2], pelvis(total);
    std::vector<Root> roots(total);
    foot[0].resize(total);
    foot[1].resize(total);
    Placement at;
    for (uint32_t i = 0; i < total; ++i) {
        const auto f = library.frame(i);
        place(body, f.pose, at);
        for (size_t side = 0; side < 2; ++side) foot[side][i] = at.position[size_t(feet[side])];
        pelvis[i] = f.pose.pelvis;
        roots[i] = f.root;
    }
    for (const auto& clip : library.clips()) {
        const uint32_t first = clip.first, last = clip.first + clip.count - 1;
        // A loop goes on from its last frame with one more step like the one before.
        const Root lap = compose(relative(roots[first], roots[last]), relative(roots[last - 1], roots[last]));
        const auto ahead = [&](uint32_t frame, uint32_t steps) {
            uint32_t to = frame + steps;
            if (to <= last) return relative(roots[frame], roots[to]);
            if (!clip.loop) return relative(roots[frame], roots[last]);
            Root base = roots[first];
            for (; to > last; to -= clip.count) base = compose(base, lap);
            return relative(roots[frame], compose(base, relative(roots[first], roots[to])));
        };
        const auto neighbour = [&](uint32_t frame, bool next) {
            if (next) return frame < last ? frame + 1 : clip.loop ? first : last;
            return frame > first ? frame - 1 : clip.loop ? last : first;
        };
        for (uint32_t i = first; i <= last; ++i) {
            const auto before = neighbour(i, false), after = neighbour(i, true);
            // Joint speeds include the root's own, so that a standing foot has none.
            const Root step = after != i ? ahead(i, 1) : relative(roots[before], roots[i]);
            speeds[i] = Vec3{step.x, 0, step.z} * rate;
            turns[i] = step.yaw * rate;
            const float spread = before == i || after == i ? rate : rate * .5f;
            const auto speed = [&](const std::vector<Vec3>& p) {
                const Vec3 spin = cross({0, turns[i], 0}, p[i]);
                return (p[after] - p[before]) * spread + speeds[i] + spin;
            };
            auto& f = features[i];
            put(f, 0, foot[0][i]);
            put(f, 3, foot[1][i]);
            put(f, 6, speed(foot[0]));
            put(f, 9, speed(foot[1]));
            put(f, 12, speed(pelvis));
            for (size_t k = 0; k < size_t(PathPoints); ++k) {
                const Root r = ahead(i, uint32_t(std::lround(PathTimes[k] * rate)));
                if (k == 1) leads[i] = {r.x, 0, r.z};
                f[15 + 2 * k] = r.x;
                f[16 + 2 * k] = r.z;
                f[15 + 2 * PathPoints + 2 * k] = std::sin(r.yaw);
                f[16 + 2 * PathPoints + 2 * k] = std::cos(r.yaw);
            }
        }
        const uint32_t tail = clip.loop ? 0 : std::min(clip.count - 1, uint32_t(std::lround(rate)));
        // Travelling frames are kept apart from standing ones. A start that has
        // yet to get going counts as standing: chosen again and again, it would never leave.
        const auto going = [&](uint32_t i) { return travels(i) && length(speeds[i]) > .2f; };
        for (uint32_t i = first; i < first + clip.count - tail; ++i) {
            if (i == first || going(i) != going(i - 1)) ranges.push_back({i, 0, clip.tags, going(i)});
            ++ranges.back().count;
        }
    }

    // Each group is divided by its own spread, not each number by its own:
    // the axes of one position keep their proportions.
    struct Group {
        size_t first, count;
        float weight;
    };
    const Group groups[]{{0, 3, weights.feet},          {3, 3, weights.feet},         {6, 3, weights.feetVelocity},
                         {9, 3, weights.feetVelocity},  {12, 3, weights.pelvisVelocity},
                         {15, 2 * PathPoints, weights.path}, {15 + 2 * PathPoints, 2 * PathPoints, weights.facing}};
    for (const auto& g : groups) {
        double spread = 0;
        for (size_t c = g.first; c < g.first + g.count; ++c) {
            double sum = 0, square = 0;
            for (const auto& f : features) sum += f[c];
            const double middle = total ? sum / double(total) : 0;
            for (const auto& f : features) square += (f[c] - middle) * (f[c] - middle);
            mean[c] = float(middle);
            spread += total ? square / double(total) : 0;
        }
        const float sigma = std::max(.05f, float(std::sqrt(spread / double(g.count))));
        for (size_t c = g.first; c < g.first + g.count; ++c) scale[c] = g.weight / sigma;
    }
    for (auto& f : features)
        for (size_t c = 0; c < FeatureCount; ++c) f[c] = (f[c] - mean[c]) * scale[c];

    const auto boxes = [&](uint32_t size) {
        std::vector<Box> out((total + size - 1) / size);
        for (size_t b = 0; b < out.size(); ++b) {
            out[b].low.fill(std::numeric_limits<float>::max());
            out[b].high.fill(std::numeric_limits<float>::lowest());
            for (size_t i = b * size; i < std::min(total, (b + 1) * size); ++i)
                for (size_t c = 0; c < FeatureCount; ++c) {
                    out[b].low[c] = std::min(out[b].low[c], features[i][c]);
                    out[b].high[c] = std::max(out[b].high[c], features[i][c]);
                }
        }
        return out;
    };
    small = boxes(Small);
    large = boxes(Large);
}

Feature Database::query(uint32_t frame, const Path& path) const {
    Feature f = features[frame];
    const auto set = [&](size_t c, float v) { f[c] = (v - mean[c]) * scale[c]; };
    // The hips' bob comes from the clip, their travel from the character. With
    // the clip's own travel, staying in a clip that stands would look free.
    set(12, path.velocity.x);
    set(14, path.velocity.z);
    for (size_t k = 0; k < size_t(PathPoints); ++k) {
        set(15 + 2 * k, path.position[k].x);
        set(16 + 2 * k, path.position[k].z);
        set(15 + 2 * PathPoints + 2 * k, std::sin(path.yaw[k]));
        set(16 + 2 * PathPoints + 2 * k, std::cos(path.yaw[k]));
    }
    return f;
}

float Database::cost(const Feature& query, uint32_t frame) const { return squaredCost(query, features[frame]); }

int Database::searchAll(const Feature& query, uint32_t tags, float& best, bool travelling) const {
    int found = -1;
    for (const auto& r : ranges) {
        if (!(r.tags & tags) || (travelling && !r.travels)) continue;
        for (uint32_t i = r.first; i < r.first + r.count; ++i)
            if (const float c = squaredCost(query, features[i]); c < best) {
                best = c;
                found = int(i);
            }
    }
    return found;
}

int Database::begin(const Path& path, uint32_t tags, bool travelling) const {
    int found = -1;
    float best = std::numeric_limits<float>::max();
    for (const auto& r : ranges) {
        if (!(r.tags & tags) || (travelling && !r.travels) || !r.count) continue;
        const Feature wanted = query(r.first, path);
        for (uint32_t i = r.first; i < r.first + r.count; ++i) {
            // The feet come first, then the hips' velocity with their bob at 13.
            float sum = 0;
            for (size_t c = 12; c < FeatureCount; ++c)
                if (c != 13) sum += (wanted[c] - features[i][c]) * (wanted[c] - features[i][c]);
            if (sum < best) {
                best = sum;
                found = int(i);
            }
        }
    }
    return found;
}

int Database::search(const Feature& query, uint32_t tags, float& best, bool travelling) const {
    // The distance to a box bounds every frame inside it, so most are skipped.
    const auto toBox = [&](const Box& b) {
        float sum = 0;
        for (size_t c = 0; c < FeatureCount; ++c) {
            const float d = query[c] - std::clamp(query[c], b.low[c], b.high[c]);
            sum += d * d;
        }
        return sum;
    };
    int found = -1;
    for (const auto& r : ranges) {
        if (!(r.tags & tags) || (travelling && !r.travels)) continue;
        const uint32_t end = r.first + r.count;
        for (uint32_t i = r.first; i < end;) {
            const uint32_t nextLarge = std::min(end, (i / Large + 1) * Large);
            if (toBox(large[i / Large]) >= best) {
                i = nextLarge;
                continue;
            }
            while (i < nextLarge) {
                const uint32_t nextSmall = std::min(nextLarge, (i / Small + 1) * Small);
                if (toBox(small[i / Small]) >= best) {
                    i = nextSmall;
                    continue;
                }
                for (; i < nextSmall; ++i)
                    if (const float c = squaredCost(query, features[i]); c < best) {
                        best = c;
                        found = int(i);
                    }
            }
        }
    }
    return found;
}

size_t Database::bytes() const {
    return features.size() * (sizeof(Feature) + 2 * sizeof(Vec3) + sizeof(float)) + (small.size() + large.size()) * sizeof(Box);
}

void Inertializer::start(size_t joints, const Pose& shown, const Pose& shownBefore, const Pose& next,
                         const Pose& nextBefore, float dt) {
    const float rate = dt > 0 ? 1 / dt : 0.f;
    pelvis = shown.pelvis - next.pelvis;
    pelvisSpeed = ((shown.pelvis - shownBefore.pelvis) - (next.pelvis - nextBefore.pelvis)) * rate;
    for (size_t j = 0; j < joints; ++j) {
        turn[j] = toVector(shown.rotation[j] * inverse(next.rotation[j]));
        const Vec3 before = toVector(shownBefore.rotation[j] * inverse(nextBefore.rotation[j]));
        // The offset's own rate of change, kept sane across the half turn
        // where a rotation vector flips sides.
        Vec3 speed = (turn[j] - before) * rate;
        const float size = length(speed);
        if (size > 20) speed *= 20 / size;
        turnSpeed[j] = speed;
    }
}

void Inertializer::apply(size_t joints, Pose& pose, float halfLife, float dt) {
    decay(pelvis, pelvisSpeed, halfLife, dt);
    pose.pelvis += pelvis;
    for (size_t j = 0; j < joints; ++j) {
        decay(turn[j], turnSpeed[j], halfLife, dt);
        pose.rotation[j] = normalize(fromVector(turn[j]) * pose.rotation[j]);
    }
}

void Player::update(const Library& library, const Database& database, const Path& path, uint32_t tags, float speed,
                    float dt, const PlayerSettings& settings) {
    const auto clips = library.clips();
    if (clips.empty()) return;
    const size_t joints = library.skeleton().size();
    const float rate = library.rate();
    const auto frameAt = [&](int clip, float seconds) {
        const auto& c = clips[size_t(clip)];
        auto k = uint32_t(std::max(0.f, seconds * rate));
        k = c.loop ? k % c.count : std::min(k, c.count - 1);
        return c.first + k;
    };
    const bool first = playing < 0;
    if (first) {
        // Nothing shown yet: any frame that goes the right way will do.
        for (const auto& c : clips)
            if (c.tags & tags) {
                current = c.first;
                break;
            }
    }
    sinceSearch += dt;
    sinceJump += dt;
    const bool ending = !first && !clips[size_t(playing)].loop &&
                        time * rate + rate * .25f > float(clips[size_t(playing)].count - 1);
    const bool changed = tags != wanted;
    wanted = tags;
    if (first || ending || changed || sinceSearch >= settings.interval) {
        sinceSearch = 0;
        // A clip played faster covers the same way as one of faster people.
        Path asked = path;
        const float share = 1 / (1 + (tempo - 1) * settings.forgiving);
        asked.velocity *= share;
        for (auto& p : asked.position) p *= share;
        const Feature query = database.query(current, asked);
        // While the character travels, a body that stands would be carried along.
        const bool travelling = length(path.velocity) > .5f && length(path.position[1]) > .3f;
        const bool stay = !first && !ending && (clips[size_t(playing)].tags & tags) && (!travelling || database.travels(current));
        const float here = stay ? database.cost(query, current) : std::numeric_limits<float>::max();
        const float loyalty = sinceJump < settings.minimumStay ? .5f : settings.loyalty;
        float best = stay ? std::min(here * (1 - loyalty), here - settings.worth) : here;
        const auto look = [&](bool moving) {
            return first ? database.begin(path, tags, moving) : database.search(query, tags, best, moving);
        };
        int found = look(travelling);
        if (found < 0 && !stay) found = look(false); // Nothing of this kind travels.
        // A frame a few steps along the same clip is where playback is going anyway.
        const bool nearby = !first && found >= 0 && library.clipOf(uint32_t(found)) == playing &&
                            std::abs(found - int(current)) < int(rate * .2f);
        if (found >= 0 && (!nearby || ending)) {
            const int clip = library.clipOf(uint32_t(found));
            const float at = float(uint32_t(found) - clips[size_t(clip)].first) / rate;
            const Pose next = library.sample(clip, at).pose;
            if (first) {
                shown = shownBefore = next;
            } else {
                const float step = lastStep > 0 ? lastStep : 1 / 60.f;
                const Pose before = library.sample(clip, std::max(0.f, at - step * tempo)).pose;
                gap.start(joints, shown, shownBefore, next, before, step);
                ++changes;
            }
            playing = clip;
            time = at;
            current = uint32_t(found);
            sinceJump = 0;
        }
    }
    if (playing < 0) return;

    // Keep step with the ground actually covered.
    const float covered = length(database.velocity(current));
    const float goal = covered > .3f && speed > .1f ? std::clamp(speed / covered, settings.slowest, settings.fastest) : 1.f;
    tempo += (goal - tempo) * (1 - std::exp(-12 * dt));
    if (dt > 0) {
        time += dt * tempo;
        const auto& c = clips[size_t(playing)];
        if (c.loop) time = std::fmod(time, float(c.count) / rate);
        shownBefore = shown;
        lastStep = dt;
    }
    const auto now = library.sample(playing, time);
    current = frameAt(playing, time);
    feet = now.contacts;
    ground = database.velocity(current) * tempo;
    shown = now.pose;
    gap.apply(joints, shown, settings.halfLife, dt);
}

} // namespace be::motion
