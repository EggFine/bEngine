#include "Modules/Motion/Motion.hpp"

#include <cstring>
#include <stdexcept>

namespace be::motion {
namespace {

constexpr float PelvisRange = 8.f; // Metres either way in 16 bits, a quarter of a millimetre a step.
constexpr size_t FixedBytes = 3 * sizeof(float) + 3 * sizeof(int16_t) + 2;

// The three smallest components at 15 bits each and which one was dropped. The
// largest error is about a hundredth of a degree.
constexpr float QuatRange = .70710678f;
void packQuat(Quat q, uint8_t* out) {
    const float c[4]{q.x, q.y, q.z, q.w};
    int largest = 0;
    for (int i = 1; i < 4; ++i)
        if (std::abs(c[i]) > std::abs(c[largest])) largest = i;
    const float sign = c[largest] < 0 ? -1.f : 1.f;
    uint64_t bits = uint64_t(largest);
    for (int i = 0, slot = 0; i < 4; ++i) {
        if (i == largest) continue;
        const float unit = std::clamp(sign * c[i] / QuatRange, -1.f, 1.f) * .5f + .5f;
        bits |= uint64_t(std::lround(unit * 32767.f)) << (2 + 15 * slot++);
    }
    for (int i = 0; i < 6; ++i) out[i] = uint8_t(bits >> (8 * i));
}
Quat unpackQuat(const uint8_t* in) {
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= uint64_t(in[i]) << (8 * i);
    const int largest = int(bits & 3);
    float c[4]{}, rest = 1;
    for (int i = 0, slot = 0; i < 4; ++i) {
        if (i == largest) continue;
        c[i] = (float((bits >> (2 + 15 * slot++)) & 32767) / 32767.f * 2 - 1) * QuatRange;
        rest -= c[i] * c[i];
    }
    c[largest] = std::sqrt(std::max(0.f, rest));
    return {c[0], c[1], c[2], c[3]};
}

struct Writer {
    std::string out;
    template <class T> void put(T value) { out.append(reinterpret_cast<const char*>(&value), sizeof value); }
    void text(const std::string& s) {
        put(uint32_t(s.size()));
        out += s;
    }
};
struct Reader {
    std::string_view in;
    template <class T> T get() {
        T value;
        std::memcpy(&value, take(sizeof value).data(), sizeof value);
        return value;
    }
    std::string text() { return std::string(take(get<uint32_t>())); }
    std::string_view take(size_t n) {
        if (n > in.size()) throw std::runtime_error("Motion library is cut short");
        const auto part = in.substr(0, n);
        in.remove_prefix(n);
        return part;
    }
};
constexpr uint32_t Magic = 0x4c4d4562; // "bEML"

} // namespace

uint32_t libraryVersion() { return LibraryVersion; }

int Skeleton::find(std::string_view name) const {
    for (size_t i = 0; i < joints.size(); ++i)
        if (joints[i].name == name) return int(i);
    return -1;
}

void place(const Skeleton& skeleton, const Pose& pose, Placement& out) {
    out.position[0] = pose.pelvis;
    out.rotation[0] = pose.rotation[0];
    for (size_t i = 1; i < skeleton.size(); ++i) {
        const auto parent = size_t(skeleton.joints[i].parent);
        out.position[i] = out.position[parent] + rotate(out.rotation[parent], skeleton.joints[i].offset);
        out.rotation[i] = out.rotation[parent] * pose.rotation[i];
    }
}

Root blend(Root a, Root b, float t) {
    return {a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t, a.yaw + wrapAngle(b.yaw - a.yaw) * t};
}

Library::Library(Skeleton skeleton, float framesPerSecond) : body(std::move(skeleton)), fps(framesPerSecond) {
    if (body.size() > size_t(MaxJoints)) throw std::runtime_error("Motion skeleton has too many joints");
    for (size_t i = 0; i < body.size(); ++i)
        if (body.joints[i].parent >= int(i) || (i > 0) != (body.joints[i].parent >= 0))
            throw std::runtime_error("Motion skeleton needs one root and parents first");
}

void Library::add(std::string name, std::span<const Frame> frames, uint32_t tags, bool loop) {
    if (frames.size() < 2) throw std::runtime_error("A clip needs at least two frames: " + name);
    if (!packed.empty()) throw std::runtime_error("Motion library is already packed");
    list.push_back({std::move(name), count, uint32_t(frames.size()), tags, loop});
    pending.insert(pending.end(), frames.begin(), frames.end());
    count += uint32_t(frames.size());
}

void Library::pack() {
    animated.clear();
    for (size_t j = 0; j < body.size(); ++j)
        for (const auto& f : pending)
            if (std::abs(f.pose.rotation[j].w) < .9999999f) {
                animated.push_back(int(j));
                break;
            }
    stride = FixedBytes + 6 * animated.size();
    packed.resize(stride * count);
    for (size_t i = 0; i < pending.size(); ++i) {
        const auto& f = pending[i];
        auto* out = packed.data() + i * stride;
        const float root[3]{f.root.x, f.root.z, f.root.yaw};
        std::memcpy(out, root, sizeof root);
        out += sizeof root;
        for (float v : {f.pose.pelvis.x, f.pose.pelvis.y, f.pose.pelvis.z}) {
            const auto q = int16_t(std::lround(std::clamp(v / PelvisRange, -1.f, 1.f) * 32767.f));
            std::memcpy(out, &q, sizeof q);
            out += sizeof q;
        }
        *out++ = f.contacts;
        *out++ = 0;
        for (int j : animated) {
            packQuat(normalize(f.pose.rotation[size_t(j)]), out);
            out += 6;
        }
    }
    pending.clear();
    pending.shrink_to_fit();
}

Frame Library::frame(uint32_t index) const {
    const auto* in = packed.data() + size_t(index) * stride;
    Frame f;
    float root[3];
    std::memcpy(root, in, sizeof root);
    f.root = {root[0], root[1], root[2]};
    in += sizeof root;
    int16_t p[3];
    std::memcpy(p, in, sizeof p);
    in += sizeof p;
    f.pose.pelvis = Vec3{float(p[0]), float(p[1]), float(p[2])} * (PelvisRange / 32767.f);
    f.contacts = *in;
    in += 2;
    for (int j : animated) {
        f.pose.rotation[size_t(j)] = unpackQuat(in);
        in += 6;
    }
    return f;
}

Frame Library::sample(int clip, float seconds) const {
    const auto& c = list.at(size_t(clip));
    float at = seconds * fps;
    // A loop has as many steps as frames: the last one leads back to the first.
    if (c.loop) at -= std::floor(at / float(c.count)) * float(c.count);
    else at = std::clamp(at, 0.f, float(c.count - 1));
    const auto low = std::min(uint32_t(at), c.count - 1);
    const auto high = low + 1 < c.count ? low + 1 : c.loop ? 0 : low;
    const float t = at - float(low);
    Frame a = frame(c.first + low);
    if (high == low || t <= 0) return a;
    const Frame b = frame(c.first + high);
    if (high > low) a.root = blend(a.root, b.root, t); // The root of a loop starts over.
    a.pose.pelvis = lerp(a.pose.pelvis, b.pose.pelvis, t);
    for (int j : animated) a.pose.rotation[size_t(j)] = blend(a.pose.rotation[size_t(j)], b.pose.rotation[size_t(j)], t);
    if (t > .5f) a.contacts = b.contacts;
    return a;
}

int Library::clipOf(uint32_t index) const {
    const auto after = std::upper_bound(list.begin(), list.end(), index,
                                        [](uint32_t value, const Clip& c) { return value < c.first; });
    return int(after - list.begin()) - 1;
}

void Library::matrices(uint32_t index, std::span<std::array<float, 12>> palette) const {
    Placement at;
    place(body, frame(index).pose, at);
    // Rest positions in the character's frame, summed from the offsets.
    std::array<Vec3, MaxJoints> rest;
    for (size_t j = 0; j < std::min(body.size(), palette.size()); ++j) {
        const auto& joint = body.joints[j];
        rest[j] = joint.offset + (joint.parent < 0 ? Vec3{} : rest[size_t(joint.parent)]);
        const Quat q = at.rotation[j];
        const Vec3 x = rotate(q, {1, 0, 0}), y = rotate(q, {0, 1, 0}), z = rotate(q, {0, 0, 1});
        const Vec3 t = at.position[j] - rotate(q, rest[j]);
        palette[j] = {x.x, y.x, z.x, t.x, x.y, y.y, z.y, t.y, x.z, y.z, z.z, t.z};
    }
}

std::string Library::bytes() const {
    if (count && packed.empty()) throw std::runtime_error("Motion library is not packed");
    Writer w;
    w.put(Magic);
    w.put(LibraryVersion);
    w.put(fps);
    w.put(count);
    w.put(uint32_t(body.size()));
    w.put(uint32_t(animated.size()));
    w.put(uint32_t(list.size()));
    for (const auto& j : body.joints) {
        w.text(j.name);
        w.put(int32_t(j.parent));
        w.put(j.offset);
    }
    for (int j : animated) w.put(int32_t(j));
    for (const auto& c : list) {
        w.text(c.name);
        w.put(c.first);
        w.put(c.count);
        w.put(c.tags);
        w.put(uint32_t(c.loop));
    }
    w.out.append(reinterpret_cast<const char*>(packed.data()), packed.size());
    return std::move(w.out);
}

Library Library::parse(std::string_view bytes) {
    Reader r{bytes};
    if (r.get<uint32_t>() != Magic) throw std::runtime_error("Not a motion library");
    if (r.get<uint32_t>() != LibraryVersion) throw std::runtime_error("Motion library has another version");
    const auto rate = r.get<float>();
    const auto frames = r.get<uint32_t>();
    const auto joints = r.get<uint32_t>(), moving = r.get<uint32_t>(), clips = r.get<uint32_t>();
    if (joints > uint32_t(MaxJoints) || moving > joints || !(rate > 0)) throw std::runtime_error("Motion library is damaged");
    Skeleton skeleton;
    for (uint32_t i = 0; i < joints; ++i) {
        Joint j;
        j.name = r.text();
        j.parent = r.get<int32_t>();
        j.offset = r.get<Vec3>();
        skeleton.joints.push_back(std::move(j));
    }
    Library library(std::move(skeleton), rate);
    for (uint32_t i = 0; i < moving; ++i) {
        const auto j = r.get<int32_t>();
        if (j < 0 || j >= int32_t(joints)) throw std::runtime_error("Motion library is damaged");
        library.animated.push_back(j);
    }
    for (uint32_t i = 0; i < clips; ++i) {
        Clip c;
        c.name = r.text();
        c.first = r.get<uint32_t>();
        c.count = r.get<uint32_t>();
        c.tags = r.get<uint32_t>();
        c.loop = r.get<uint32_t>() != 0;
        if (c.count < 2 || c.first != library.count) throw std::runtime_error("Motion library is damaged");
        library.count += c.count;
        library.list.push_back(std::move(c));
    }
    if (library.count != frames) throw std::runtime_error("Motion library is damaged");
    library.stride = FixedBytes + 6 * library.animated.size();
    const auto data = r.take(library.stride * frames);
    library.packed.assign(data.begin(), data.end());
    return library;
}

} // namespace be::motion
