#include "Assets/ModelCache.hpp"
#include "Core/File.hpp"
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <algorithm>
#include <stdexcept>

namespace be {
namespace {
constexpr size_t maxBytes = 32 * 1024 * 1024;
void require(bool good) {
    if (!good) throw std::runtime_error("Expected an embedded, static glTF triangle model");
}
bool visible(const cgltf_data& data, const cgltf_node& node) {
    const auto* scene = data.scene ? data.scene : data.scenes_count ? data.scenes : nullptr;
    if (!scene) return true;
    const auto* root = &node;
    size_t depth = 0;
    while (root->parent) {
        require(++depth <= data.nodes_count);
        root = root->parent;
    }
    for (size_t j = 0; j < scene->nodes_count; ++j)
        if (scene->nodes[j] == root) return true;
    return false;
}
Mesh decode(std::string_view bytes, ModelParts* parts) {
    require(!bytes.empty() && bytes.size() <= maxBytes);
    cgltf_options options{};
    cgltf_data* raw = nullptr;
    require(cgltf_parse(&options, bytes.data(), bytes.size(), &raw) == cgltf_result_success);
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    size_t remaining = maxBytes;
    for (size_t j = 0; j < data->buffers_count; ++j) {
        const auto& buffer = data->buffers[j];
        require(buffer.size <= remaining);
        if (buffer.uri) require(std::string_view(buffer.uri).starts_with("data:"));
        remaining -= buffer.size;
    }
    require(cgltf_load_buffers(&options, data.get(), nullptr) == cgltf_result_success);
    require(cgltf_validate(data.get()) == cgltf_result_success);
    Mesh combined;
    size_t available = 1500000;
    for (size_t n = 0; n < data->nodes_count; ++n) {
        auto& node = data->nodes[n];
        if (!node.mesh || !visible(*data, node)) continue;
        require(!node.skin && !node.has_mesh_gpu_instancing);
        Mesh* part = &combined;
        if (parts) {
            require(node.name && *node.name);
            const auto [it, inserted] = parts->try_emplace(node.name);
            require(inserted);
            part = &it->second;
        }
        auto& mesh = *part;
        glm::mat4 world(1);
        if (!parts) cgltf_node_transform_world(&node, glm::value_ptr(world));
        require(std::abs(glm::determinant(glm::mat3(world))) > 1.e-9f);
        const auto normal = glm::transpose(glm::inverse(glm::mat3(world)));
        for (size_t k = 0; k < node.mesh->primitives_count; ++k) {
            const auto& p = node.mesh->primitives[k];
            require(p.type == cgltf_primitive_type_triangles && !p.has_draco_mesh_compression);
            const auto* pos = cgltf_find_accessor(&p, cgltf_attribute_type_position, 0);
            const auto* normals = cgltf_find_accessor(&p, cgltf_attribute_type_normal, 0);
            const auto* colors = cgltf_find_accessor(&p, cgltf_attribute_type_color, 0);
            require(pos && pos->type == cgltf_type_vec3);
            const size_t count = p.indices ? p.indices->count : pos->count;
            require(count % 3 == 0 && count <= available);
            available -= count;
            glm::vec2 finish{.65f, 0};
            if (parts && p.material) {
                if (p.material->has_pbr_metallic_roughness)
                    finish.x = p.material->pbr_metallic_roughness.roughness_factor;
                const auto* e = p.material->emissive_factor;
                finish.y = std::max({e[0], e[1], e[2]});
                require(std::isfinite(finish.x) && std::isfinite(finish.y));
            }
            // Normal-bearing indexed meshes share vertices within each primitive.
            std::vector<uint32_t> remap;
            if (parts && normals && p.indices) {
                require(pos->count <= 1500000);
                remap.assign(pos->count, UINT32_MAX);
            }
            glm::vec4 factor(1);
            if (p.material && p.material->has_pbr_metallic_roughness)
                factor = glm::make_vec4(p.material->pbr_metallic_roughness.base_color_factor);
            for (size_t i = 0; i < count; ++i) {
                const size_t id = p.indices ? cgltf_accessor_read_index(p.indices, i) : i;
                require(id < pos->count);
                if (!remap.empty()) {
                    if (remap[id] != UINT32_MAX) {
                        mesh.indices.push_back(remap[id]);
                        continue;
                    }
                    remap[id] = uint32_t(mesh.vertices.size());
                }
                glm::vec3 v{}, dir{};
                glm::vec4 color(1);
                require(cgltf_accessor_read_float(pos, id, &v.x, 3) != 0);
                if (colors) require(cgltf_accessor_read_float(colors, id, &color.x, 4) != 0);
                if (normals) {
                    require(cgltf_accessor_read_float(normals, id, &dir.x, 3) != 0);
                    dir = normal * dir;
                    if (glm::length(dir) > 0) dir = glm::normalize(dir);
                }
                const auto point = glm::vec3(world * glm::vec4(v, 1));
                require(!glm::any(glm::isnan(point)) && !glm::any(glm::isinf(point)));
                mesh.indices.push_back(uint32_t(mesh.vertices.size()));
                mesh.vertices.push_back({point, dir, factor * color});
                if (parts) mesh.vertices.back().uv1 = finish;
                if (!normals && i % 3 == 2) {
                    auto* t = mesh.vertices.data() + mesh.vertices.size() - 3;
                    auto face = glm::cross(t[1].position - t[0].position, t[2].position - t[0].position);
                    if (glm::length(face) > 0) face = glm::normalize(face);
                    for (int j = 0; j < 3; ++j) t[j].normal = face;
                }
            }
        }
        if (parts) require(!mesh.indices.empty());
    }
    require(available < 1500000);
    return combined;
}
} // namespace
Mesh decodeModel(std::string_view bytes) {
    return decode(bytes, nullptr);
}
ModelParts decodeModelParts(std::string_view bytes) {
    ModelParts parts;
    decode(bytes, &parts);
    return parts;
}
const Mesh& ModelCache::load(const std::filesystem::path& path) {
    const auto key = std::filesystem::absolute(path).lexically_normal();
    if (auto it = models_.find(key); it != models_.end()) return it->second;
    return models_.emplace(key, decodeModel(readFile(key, maxBytes))).first->second;
}
} // namespace be
