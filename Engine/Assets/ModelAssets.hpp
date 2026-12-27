#pragma once
#include "Assets/AssetManager.hpp"
#include "Assets/ModelCache.hpp"

namespace be::assets {
// The same embedded, static triangle format used by the canvas.
inline void registerModels(AssetManager& manager) {
    manager.loader<Mesh>([](const AssetSource& src) {
        auto mesh = decodeModel(src.read());
        const size_t size = sizeof(mesh) + mesh.vertices.capacity() * sizeof(Vertex) +
            (mesh.indices.capacity() + mesh.lodIndices.capacity()) * sizeof(uint32_t) +
            mesh.parts.capacity() * sizeof(DrawRange) + mesh.materials.capacity() * sizeof(Material);
        return Decoded<Mesh>{std::move(mesh), size};
    });
}
} // namespace be::assets
