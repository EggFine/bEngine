#include "Renderer/Perspective.hpp"
#include "Gyroscope.hpp"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

using glm::vec2;
using glm::vec3;
using glm::vec4;
using glm::quat;
constexpr float pi = std::numbers::pi_v<float>;
constexpr float tau = 2 * pi;
constexpr vec3 axisX{1, 0, 0}, axisY{0, 1, 0}, axisZ{0, 0, 1};
constexpr vec4 graphite{0.075f, 0.098f, 0.123f, 0};
constexpr vec4 steel{0.44f, 0.50f, 0.57f, 1};
constexpr vec4 brass{0.91f, 0.38f, 0.072f, 1};
constexpr vec4 titanium{0.18f, 0.23f, 0.27f, 1};
constexpr vec4 amber{6.8f, 0.82f, 0.043f, 2};
constexpr vec4 ivory{0.90f, 0.85f, 0.68f, 0};

struct Builder {
    be::Mesh mesh;

    void part(bool solidOnly = false) {
        mesh.parts.push_back({static_cast<uint32_t>(mesh.indices.size()), 0, solidOnly});
    }

    void triangle(uint32_t a, uint32_t b, uint32_t c) {
        mesh.indices.insert(mesh.indices.end(), {a,b,c});
        mesh.parts.back().indexCount += 3;
    }

    // Revolve a two-point profile around local Y. Each profile segment has
    // its own normals, so machined edges stay sharp while curves stay smooth.
    void strip(vec2 a, vec2 b, vec4 material, int steps = 160, float start = 0, float arc = tau,
               quat orientation = {1,0,0,0}) {
        const vec2 n = glm::normalize(vec2{b.y - a.y, a.x - b.x});
        for (int i = 0; i <= steps; ++i) {
            const float theta = start + arc * float(i) / float(steps);
            const vec3 radial{std::cos(theta), 0, std::sin(theta)};
            const vec3 normal = orientation * (radial * n.x + axisY * n.y);
            const auto k = static_cast<uint32_t>(mesh.vertices.size());
            for (auto p : {a,b}) {
                const auto point = orientation * (radial * p.x + axisY * p.y);
                mesh.vertices.push_back({point, normal, material});
            }
            if (i) {
                if (a.x > 0) triangle(k - 2, k - 1, k);
                if (b.x > 0) triangle(k, k - 1, k + 1);
            }
        }
    }

    void band(float inner, float outer, float y, float height, float bevel, vec4 material,
              quat axis = {1,0,0,0}, int steps = 160) {
        const float lo = y - height * 0.5f, hi = y + height * 0.5f;
        const float inset = inner == 0 ? 0 : bevel;
        const vec2 profile[] = {
            {outer,lo+bevel}, {outer,hi-bevel}, {outer-bevel,hi}, {inner+inset,hi},
            {inner,hi-inset}, {inner,lo+inset}, {inner+inset,lo}, {outer-bevel,lo}, {outer,lo+bevel}
        };
        for (int k = 0; k < 8; ++k) {
            const auto a = profile[k], b = profile[k+1];
            if (a != b && (a.x != 0 || b.x != 0)) strip(a,b,material,steps,0,tau,axis);
        }
    }

    void ticks(float radius, float y, int count, float length, vec4 material) {
        const float step = tau / float(count);
        for (int i = 0; i < count; ++i) {
            const bool major = i % 5 == 0;
            const float width = step * (major ? 0.27f : 0.115f);
            const float size = length * (major ? 1.0f : 0.42f);
            strip({radius,y}, {radius-size,y}, material, 1, float(i)*step-width/2, width);
        }
    }

    void hoop(float r, float width, float height, vec4 alloy) {
        const float in = r - width/2, out = r + width/2;
        band(in, out, 0, height, 0.017f, alloy);
        band(out-0.002f, out+0.003f, 0, height*0.56f, 0.001f, graphite);
        band(in-0.003f, in+0.003f, 0, 0.028f, 0.002f, amber);
        for (int i = 0; i < 24; ++i) {
            const float arc = tau / 24;
            strip({out+0.004f,-0.008f}, {out+0.004f,0.008f},
                  i%6 == 0 ? ivory : amber, 8, float(i)*arc+0.017f, arc-0.034f);
        }
        for (float side : {-1.0f, 1.0f}) {
            const float y = (height/2 + 0.001f) * side;
            strip({in+0.031f,y}, {in+0.022f,y}, graphite);
            ticks(out-0.021f, y, 120, width*0.46f, ivory);
        }
    }

    // Coaxial stepped bearings join each pair of freely rotating rings.
    void pivots(float radius, float span, vec3 direction) {
        for (float sign : {-1.0f, 1.0f}) {
            const auto axis = glm::angleAxis(sign * pi/2, direction);
            const float end = radius + span/2;
            band(0,0.067f,radius,span,0.008f,steel,axis,40);
            band(0,0.101f,radius,0.074f,0.009f,graphite,axis,48);
            band(0.1f,0.105f,radius,0.019f,0.001f,brass,axis,48);
            band(0,0.125f,end,0.058f,0.012f,titanium,axis,48);
            band(0.067f,0.100f,end+0.03f,0.012f,0.004f,brass,axis,48);
            band(0,0.055f,end+0.032f,0.019f,0.003f,graphite,axis,6);
            band(0,0.024f,end+0.044f,0.005f,0.001f,amber,axis,24);
        }
    }

    void pedestal() {
        band(0,1.63f,-1.878f,0.14f,0.031f,graphite);
        band(0,1.57f,-1.782f,0.075f,0.012f,titanium);
        band(1.57f,1.578f,-1.77f,0.014f,0.002f,amber);
        band(0,1.60f,-1.69f,0.12f,0.024f,graphite);
        band(1.577f,1.601f,-1.68f,0.012f,0.002f,brass);
        band(0,1.37f,-1.619f,0.036f,0.008f,{0.125f,0.16f,0.20f,5});
        ticks(1.547f, -1.629f, 180, 0.116f, brass);
        for (float r : {1.347f,1.23f,0.69f,0.38f}) {
            strip({r,-1.600f},{r-0.011f,-1.600f},r > 1.3f ? brass : graphite);
        }
        strip({0.63f,-1.599f},{0.616f,-1.599f},amber);
        strip({0.45f,-1.599f},{0.443f,-1.599f},brass);
    }

    void jewel() {
        const auto point = [](int i, float y, float r) {
            const float t = tau * float(i) / 8 + (y < 0 ? 0.19f : 0);
            return vec3{r*std::cos(t),y,r*std::sin(t)};
        };
        const auto face = [this](vec3 a, vec3 b, vec3 c, float seed) {
            vec3 n = glm::normalize(glm::cross(b-a,c-a));
            if (glm::dot(n, a+b+c) < 0) n = -n;
            auto k = static_cast<uint32_t>(mesh.vertices.size());
            mesh.vertices.push_back({a,n,{seed,1,0,3}});
            mesh.vertices.push_back({b,n,{seed,0,1,3}});
            mesh.vertices.push_back({c,n,{seed,0,0,3}});
            triangle(k,k+1,k+2);
        };
        for (int i = 0; i < 8; ++i) {
            const auto a = point(i,0.084f,0.43f), b = point(i+1,0.084f,0.43f);
            const auto c = point(i,-0.09f,0.428f), d = point(i+1,-0.09f,0.428f);
            const float seed = float(i%3)*0.31f;
            face(a,b,{0,0.56f,0},seed);
            face(a,b,c,0.17f+seed);
            face(b,c,d,0.7f-seed);
            face(c,d,{0,-0.56f,0},0.96f-seed);
        }
    }
};

} // namespace

be::Mesh Gyroscope::buildMesh() {
    Builder b;
    b.part(true);
    // Far background, drawn in clip space by the scene shader.
    for (auto p : {vec3{-1,-1,1},vec3{3,-1,1},vec3{-1,3,1}}) {
        b.mesh.vertices.push_back({p,axisY,{0,0,0,-1}});
    }
    b.triangle(0,1,2);
    b.strip({100,-1.95f},{0,-1.95f},{0,0,0,4},48);
    b.part();
    b.pedestal();
    b.part();
    b.hoop(1.385f,0.151f,0.186f,titanium);
    b.pivots(1.276f,0.42f,axisZ);
    b.part();
    b.hoop(1.105f,0.137f,0.155f,brass);
    b.pivots(0.968f,0.438f,axisX);
    b.part();
    b.hoop(0.823f,0.108f,0.124f,steel);
    b.part();
    b.jewel();
    return std::move(b.mesh);
}

void Gyroscope::input(const be::CameraInput& events) {
    yaw_ += events.dragX * 0.007f;
    pitch_ = std::clamp(pitch_ + events.dragY * 0.007f, -1.55f, 1.55f);
    zoom_ = std::clamp(zoom_ * std::pow(1.09f, events.wheel), 0.68f, 2.75f);
    if (events.resetView) {
        yaw_ = pitch_ = 0;
        zoom_ = 1;
    }
}

be::SceneView Gyroscope::view(be::Extent size, float t, bool wireframe) {
    const float aspect = float(size.width) / float(size.height);
    const float fov = 2 * std::atan(0.303f / (zoom_ * std::min(1.0f, aspect)));
    const vec3 eye{0,1.48f,7.8f};
    const auto orbit = glm::angleAxis(yaw_ + t*0.22f - 0.61f,axisY) * glm::angleAxis(pitch_,axisX);
    rotations_[0] = {1,0,0,0};
    rotations_[1] = rotations_[0];
    rotations_[2] = orbit * glm::angleAxis(1.07f + 0.22f*std::sin(t*0.46f),axisX);
    rotations_[3] = rotations_[2] * glm::angleAxis(-2.19f + t*0.52f,axisX);
    rotations_[4] = rotations_[3] * glm::angleAxis(0.77f - t*0.72f,axisZ);
    rotations_[5] = orbit * glm::angleAxis(0.16f,axisZ) * glm::angleAxis(t*0.69f,axisY);
    auto frame = be::perspectiveView(size, eye, {0,-0.54f,0}, fov, 0.08f, 140.0f, t);
    frame.rotations = rotations_;
    frame.wireframe = wireframe;
    return frame;
}
