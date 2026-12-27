#include "Assets/Gltf.hpp"
#include "Assets/SceneAssets.hpp"
#include "Core/File.hpp"
#include "Assets/AutoLod.hpp"
#include "Assets/TextureCook.hpp"

#include <cgltf.h>
#include <stb_image.h>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string_view>

namespace be {
namespace {

namespace fs = std::filesystem;
using namespace glm;

fs::path relativeFile(const fs::path& root, std::string_view name) {
    if (name.empty() || name.find(':') != name.npos || name.find('\0') != name.npos)
        throw std::runtime_error("Expected a local relative glTF resource");
    const auto path = fromUtf8(name);
    if (path.has_root_path()) throw std::runtime_error("Absolute glTF resource URI");
    return root / path;
}

std::vector<uint8_t> readFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto n = static_cast<std::streamoff>(file.tellg());
    if (n <= 0 || n > 1024LL * 1024 * 1024) {
        throw std::runtime_error("Missing, empty or oversized asset: " + pathText(path));
    }
    std::vector<uint8_t> data(static_cast<size_t>(n));
    if (!file.seekg(0).read(reinterpret_cast<char*>(data.data()), n)) throw std::runtime_error("Asset read failed");
    return data;
}

struct Resources {
    fs::path root;
    const AssetSource* source{};
    std::vector<uint8_t> read(std::string_view name) const {
        const auto relative = relativeFile({}, name);
        if (!source) return readFile(root / relative);
        const auto bytes = source->read(pathText(relative));
        return {bytes.begin(), bytes.end()};
    }
};

// The buffer callback keeps Windows Unicode paths intact. cgltf already decoded the URI.
cgltf_result readBuffer(const cgltf_memory_options*, const cgltf_file_options* options,
                        const char* path, cgltf_size* size, void** out) noexcept {
    try {
        const auto& root = *static_cast<const Resources*>(options->user_data);
        auto data = root.read(path);
        if (data.size() < *size) return cgltf_result_data_too_short;
        *out = std::malloc(data.size());
        if (!*out) return cgltf_result_out_of_memory;
        std::memcpy(*out, data.data(), data.size());
        *size = data.size();
        return cgltf_result_success;
    } catch (...) {
        return cgltf_result_io_error;
    }
}

void check(cgltf_result result, const char* action) {
    if (result != cgltf_result_success)
        throw std::runtime_error(std::string("glTF ") + action + " failed (" + std::to_string(int(result)) + ")");
}

std::vector<uint8_t> imageBytes(const Resources& root, const cgltf_image& source) {
    if (source.buffer_view) {
        const uint8_t* p = cgltf_buffer_view_data(source.buffer_view);
        if (!p) throw std::runtime_error("Missing embedded glTF image");
        return {p, p + source.buffer_view->size};
    }
    if (!source.uri) throw std::runtime_error("Missing glTF texture URI");
    std::string uri(source.uri);
    if (!uri.starts_with("data:")) {
        uri.resize(cgltf_decode_uri(uri.data()));
        return root.read(uri);
    }
    const auto mark = uri.find(";base64,");
    if (mark == std::string::npos) throw std::runtime_error("Expected base64 image URI");
    std::string_view encoded(uri.data()+mark+8,uri.size()-mark-8);
    while (encoded.ends_with('=')) encoded.remove_suffix(1);
    if (encoded.size()<2 || encoded.size()%4 == 1) throw std::runtime_error("Invalid base64 image");
    const size_t bytes = encoded.size()*3/4;
    cgltf_options options{};
    void* raw{};
    check(cgltf_load_buffer_base64(&options,bytes,encoded.data(),&raw),"decode image");
    std::unique_ptr<void,decltype(&std::free)> memory(raw,std::free);
    auto* p = static_cast<uint8_t*>(raw);
    return {p,p+bytes};
}

Wrap wrap(cgltf_wrap_mode mode) {
    if (mode == cgltf_wrap_mode_clamp_to_edge) return Wrap::Clamp;
    if (mode == cgltf_wrap_mode_mirrored_repeat) return Wrap::Mirror;
    return Wrap::Repeat;
}

// Sampler state comes from the glTF each load, whether the pixels are cached or not.
Texture placeholder(const cgltf_texture& texture, bool color) {
    if (!texture.image) throw std::runtime_error("Expected a PNG or JPEG texture");
    Texture result;
    result.srgb = color;
    if (texture.image->name) result.name = texture.image->name;
    else if (texture.image->uri && !std::string_view(texture.image->uri).starts_with("data:")) result.name = texture.image->uri;
    if (texture.sampler) {
        result.u = wrap(texture.sampler->wrap_s);
        result.v = wrap(texture.sampler->wrap_t);
        result.nearest = texture.sampler->mag_filter == cgltf_filter_type_nearest;
    }
    return result;
}

void decodePixels(const std::vector<uint8_t>& bytes, Texture& result) {
    int width{},height{},channels{};
    if (bytes.size() > INT_MAX ||
        !stbi_info_from_memory(bytes.data(), int(bytes.size()), &width, &height, &channels) ||
        int64_t(width)*height > 67108864) throw std::runtime_error("Invalid or oversized PNG/JPEG texture");
    std::unique_ptr<stbi_uc,decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(bytes.data(),int(bytes.size()),&width,&height,&channels,4), stbi_image_free);
    if (!pixels) throw std::runtime_error("glTF texture decode failed");
    result.width = uint32_t(width);
    result.height = uint32_t(height);
    result.rgba.assign(pixels.get(), pixels.get()+size_t(width)*height*4);
}

vec3 unit(vec3 v, vec3 fallback) {
    const float n = dot(v,v);
    return n > 1e-18f ? v/std::sqrt(n) : fallback;
}

struct Loader {
    StaticScene scene;
    const cgltf_skin* skin{};
    std::vector<SkinTarget>* targets{};
    Resources root;
    std::map<std::pair<const cgltf_texture*,TextureUse>,int> textures;
    struct Job {
        const cgltf_texture* texture;
        TextureUse use;
        int index;
    };
    std::vector<Job> jobs;
    std::map<const cgltf_material*,uint32_t> materials;
    std::map<const cgltf_primitive*,LodChain> lodCache;
    TextureProgress progress;
    bool boundsSet{};

    uint32_t material(const cgltf_material* src) {
        auto& mesh = scene.mesh;
        const auto [it, added] = materials.emplace(src, uint32_t(mesh.materials.size()));
        if (!added) return it->second;
        Material& m = mesh.materials.emplace_back();
        if (!src) return it->second;
        if (src->name) m.name = src->name;
        const auto& pbr = src->pbr_metallic_roughness;
        m.base = make_vec4(pbr.base_color_factor);
        m.metallic = pbr.metallic_factor;
        m.roughness = pbr.roughness_factor;
        m.emissive = make_vec3(src->emissive_factor);
        if (src->has_emissive_strength) m.emissive *= src->emissive_strength.emissive_strength;
        m.doubleSided = src->double_sided != 0;
        m.unlit = src->unlit != 0;
        if (src->alpha_mode == cgltf_alpha_mode_mask) m.alpha = AlphaMode::Mask;
        if (src->alpha_mode == cgltf_alpha_mode_blend) m.alpha = AlphaMode::Blend;
        m.cutoff = src->alpha_cutoff;
        if (src->normal_texture.texture) m.normalScale = src->normal_texture.scale;
        if (src->occlusion_texture.texture) m.occlusion = src->occlusion_texture.scale;
        const cgltf_texture_view* views[] = {&pbr.base_color_texture,&pbr.metallic_roughness_texture,
            &src->normal_texture,&src->occlusion_texture,&src->emissive_texture};
        for (unsigned slot=0;slot<5;++slot) {
            const auto& view = *views[slot];
            if (!view.texture) continue;
            int uv = view.texcoord;
            if (view.has_transform) {
                const auto& t = view.transform;
                if (t.has_texcoord) uv = t.texcoord;
                m.mapping[slot].offsetScale = vec4(make_vec2(t.offset),make_vec2(t.scale));
                m.mapping[slot].cosSin = {std::cos(t.rotation),std::sin(t.rotation),0,0};
            }
            if (uv < 0 || uv > 1) throw std::runtime_error("Only TEXCOORD_0 and TEXCOORD_1 are supported");
            if (uv == 1) m.uv1Mask |= 1u << slot;
            const bool srgb = slot == 0 || slot == 4;
            const auto use = slot == 2 ? TextureUse::Normal : srgb ? TextureUse::Color : TextureUse::Data;
            const auto [key,fresh] = textures.emplace(std::make_pair(view.texture,use), int(mesh.textures.size()));
            if (fresh) {
                mesh.textures.push_back(placeholder(*view.texture,srgb));
                jobs.push_back({view.texture,use,key->second});
            }
            m.textures[slot] = key->second;
        }
        return it->second;
    }

    // Decodes or loads every texture across the hardware threads. With a texture
    // cache set, misses are compressed one at a time, each across all threads.
    void resolveTextures() {
        auto& list = scene.mesh.textures;
        const bool cook = !textureCache().empty();
        std::vector<uint64_t> keys(jobs.size());
        std::vector<uint8_t> pending(jobs.size());
        std::mutex reporting;
        size_t done = 0;
        const auto report = [&] {
            std::lock_guard lock(reporting);
            ++done;
            if (progress) progress(done, jobs.size());
        };
        parallelFor(jobs.size(), [&](size_t i) {
            const auto& job = jobs[i];
            auto& t = list[size_t(job.index)];
            const auto bytes = imageBytes(root, *job.texture->image);
            if (cook) {
                keys[i] = hashBytes(bytes, uint64_t(job.use) * 2 + uint64_t(t.srgb));
                if (auto cached = loadCooked(keys[i])) {
                    cached->u = t.u; cached->v = t.v; cached->nearest = t.nearest; cached->srgb = t.srgb;
                    cached->name = std::move(t.name); cached->cooked = keys[i];
                    t = std::move(*cached);
                    noteCooked(true, 0, 99.f);
                    report();
                    return;
                }
            }
            decodePixels(bytes, t);
            pending[i] = cook;
            if (!cook) report();
        });
        for (size_t i = 0; i < jobs.size(); ++i) {
            if (!pending[i]) continue;
            auto& t = list[size_t(jobs[i].index)];
            const auto start = std::chrono::steady_clock::now();
            const float quality = cookTexture(t, jobs[i].use);
            if (storeCooked(keys[i], t)) t.cooked = keys[i];
            noteCooked(false, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), quality);
            report();
        }
    }

    void primitive(const cgltf_primitive& p, const mat4& world) {
        if (p.type != cgltf_primitive_type_triangles && p.type != cgltf_primitive_type_triangle_strip &&
            p.type != cgltf_primitive_type_triangle_fan) return;
        if (p.has_draco_mesh_compression) throw std::runtime_error("Export uncompressed glTF triangles");
        const auto* pos = cgltf_find_accessor(&p,cgltf_attribute_type_position,0);
        const auto* normal = cgltf_find_accessor(&p,cgltf_attribute_type_normal,0);
        const auto* color = cgltf_find_accessor(&p,cgltf_attribute_type_color,0);
        const auto* tex = cgltf_find_accessor(&p,cgltf_attribute_type_texcoord,0);
        const auto* tex1 = cgltf_find_accessor(&p,cgltf_attribute_type_texcoord,1);
        // Batch-authored plants can carry two scalar wind weights in an otherwise
        // unused vertex channel. Never override a real material UV set.
        if (!tex1) {
            for (size_t i=0;i<p.attributes_count;++i) {
                const auto& a=p.attributes[i];
                if (a.name && std::string_view(a.name)=="_WIND" && a.data && a.data->type==cgltf_type_vec2)
                    tex1=a.data;
            }
        }
        const auto* tan = cgltf_find_accessor(&p,cgltf_attribute_type_tangent,0);
        const auto* joints=cgltf_find_accessor(&p,cgltf_attribute_type_joints,0);
        const auto* weights=cgltf_find_accessor(&p,cgltf_attribute_type_weights,0);
        if (!pos || !pos->count) throw std::runtime_error("glTF primitive has no positions");
        if(skin && (tex1 || !joints || !weights || joints->count!=pos->count || weights->count!=pos->count ||
           joints->type!=cgltf_type_vec4 || weights->type!=cgltf_type_vec4 ||
           cgltf_find_accessor(&p,cgltf_attribute_type_weights,1)))
            throw std::runtime_error("Skinned mesh requires four influences and a free UV1");
        const mat3 basis(world);
        const float det = determinant(basis);
        if (std::abs(det)<1e-16f) return;
        const auto nmat = transpose(inverse(basis));
        auto& mesh = scene.mesh;
        const uint32_t mat = material(p.material);
        const auto first = uint32_t(mesh.vertices.size());
        if (pos->count > 16000000 - mesh.vertices.size()) throw std::runtime_error("Too many static vertices");
        mesh.vertices.resize(first+pos->count);
        vec3 lo(std::numeric_limits<float>::max()), hi(-std::numeric_limits<float>::max());
        for (size_t i=0;i<pos->count;++i) {
            const auto read = [i](const cgltf_accessor* attr, auto& dst) {
                if (attr && !cgltf_accessor_read_float(attr,i,value_ptr(dst),dst.length()))
                    throw std::runtime_error("Invalid glTF vertex attribute");
            };
            auto& v = mesh.vertices[first+i];
            v = {{0,0,0},{0,0,0},{1,1,1,1}};
            read(pos,v.position);
            v.position = vec3(world * vec4(v.position,1));
            if (!std::isfinite(dot(v.position,v.position))) throw std::runtime_error("Non-finite glTF position");
            lo = glm::min(lo,v.position);
            hi = glm::max(hi,v.position);
            read(normal,v.normal);
            if (normal) v.normal = unit(nmat * v.normal,vec3(0,1,0));
            read(tex,v.uv);
            read(tex1,v.uv1);
            if(skin){
                vec4 w{};read(weights,w);
                cgltf_uint ids[4]{};
                if(!cgltf_accessor_read_uint(joints,i,ids,4))throw std::runtime_error("Invalid skin joints");
                const float total=dot(w,vec4(1));
                if(!std::isfinite(total)||total<.00001f||any(lessThan(w,vec4(0))))
                    throw std::runtime_error("Invalid skin weights");
                float sum=0;uint32_t last=0,indices=0,code=0;
                for(int k=0;k<4;++k){
                    if(ids[k]>=skin->joints_count)throw std::runtime_error("Joint index outside palette");
                    indices|=ids[k]<<(6*k);
                    if(k==3)break;
                    sum+=w[k];
                    const uint32_t end=uint32_t(std::round(255.f*std::min(sum/total,1.f)));
                    code|=(end-last)<<(8*k);last=end;
                }
                v.uv1={float(indices),float(code)};
            }
            read(color,v.color);
            if (color && color->type == cgltf_type_vec3) v.color.w = 1;
            if (tan) {
                read(tan,v.tangent);
                v.tangent = vec4(unit(basis * vec3(v.tangent),vec3(1,0,0)),v.tangent.w*(det<0?-1.0f:1.0f));
            }
        }

        const uint32_t start = uint32_t(mesh.indices.size());
        const size_t count = p.indices ? p.indices->count : pos->count;
        const auto index = [&](size_t i) {
            const size_t local = p.indices ? cgltf_accessor_read_index(p.indices,i) : i;
            if (local>=pos->count) throw std::runtime_error("glTF index outside vertex buffer");
            return first+uint32_t(local);
        };
        for (size_t i=2;i<count;i+=p.type==cgltf_primitive_type_triangles?3:1) {
            uint32_t a=index(p.type==cgltf_primitive_type_triangle_fan?0:i-2), b=index(i-1), c=index(i);
            if (a==b || b==c || a==c) continue;
            if ((det<0) != (p.type==cgltf_primitive_type_triangle_strip && (i%2)==1)) std::swap(a,b);
            mesh.indices.insert(mesh.indices.end(),{a,b,c});
            if (!normal) {
                const auto n = cross(mesh.vertices[b].position-mesh.vertices[a].position,
                                     mesh.vertices[c].position-mesh.vertices[a].position);
                for (auto j : {a,b,c}) mesh.vertices[j].normal += n;
            }
        }
        if (!normal) {
            for (size_t i=first;i<mesh.vertices.size();++i)
                mesh.vertices[i].normal = unit(mesh.vertices[i].normal,vec3(0,1,0));
        }
        if (mesh.indices.size()==start) return;
        const auto& m = mesh.materials[mat];
        mesh.parts.push_back({start,uint32_t(mesh.indices.size()-start),m.unlit,mat,(hi+lo)*0.5f,
                              vec4(vec3(world[3]),hi.y-lo.y)});
        auto& part=mesh.parts.back();
        part.radius=glm::length(hi-lo)*.5f;
        // Authored foliage can pin the UV corners of each leaf. Untagged
        // masked geometry and all alpha-blended materials stay untouched.
        const cgltf_accessor* pins=nullptr;
        if (m.alpha==AlphaMode::Mask) {
            for (size_t i=0;i<p.attributes_count;++i) {
                const auto& a=p.attributes[i];
                if(a.name && std::string_view(a.name)=="_LOD_ANCHOR" && a.data &&
                   a.data->type==cgltf_type_scalar && a.data->count==pos->count) pins=a.data;
            }
        }
        if (!skin && (m.alpha==AlphaMode::Opaque || pins) && part.indexCount>=3*MinLodTriangles && !p.targets_count) {
            auto [slot,build]=lodCache.try_emplace(&p);
            if (build) {
                std::vector<Vertex> local(mesh.vertices.begin()+first,mesh.vertices.end());
                for (size_t i=0;i<local.size();++i) {
                    if (!cgltf_accessor_read_float(pos,i,value_ptr(local[i].position),3))
                        throw std::runtime_error("Invalid LOD vertex");
                    if (normal) cgltf_accessor_read_float(normal,i,value_ptr(local[i].normal),3);
                }
                std::vector<uint32_t> localIndices(mesh.indices.begin()+start,mesh.indices.end());
                for (auto& idx:localIndices) idx-=first;
                if (det<0)
                    for (size_t t=0;t<localIndices.size();t+=3) std::swap(localIndices[t],localIndices[t+1]);
                std::vector<uint8_t> anchors;
                if (pins) {
                    anchors.resize(pos->count);
                    for (size_t j=0;j<pos->count;++j) {
                        float value{};
                        if (!cgltf_accessor_read_float(pins,j,&value,1) || !std::isfinite(value))
                            throw std::runtime_error("Invalid LOD anchor value");
                        anchors[j]=value>.5f ? 1 : 0;
                    }
                }
                if (!pins || std::count(anchors.begin(),anchors.end(),uint8_t(1))>=4)
                    slot->second=simplifyLods(local,localIndices,anchors);
            }
            appendLods(mesh,part,slot->second,first,basis);
        }
        if (!m.unlit) {
            mesh.minimum = boundsSet ? glm::min(mesh.minimum,lo) : lo;
            mesh.maximum = boundsSet ? glm::max(mesh.maximum,hi) : hi;
            boundsSet = true;
        }
    }

    void readTargets(const cgltf_mesh& mesh,const cgltf_primitive& p,size_t first){
        const auto count=scene.mesh.vertices.size()-first;
        if(!count || !p.targets_count || !targets)return;
        for(size_t t=0;t<p.targets_count && t<mesh.target_names_count;++t){
            if(!mesh.target_names[t])continue;
            SkinTarget target{mesh.target_names[t],first,{},{}};
            for(size_t k=0;k<p.targets[t].attributes_count;++k){
                const auto& a=p.targets[t].attributes[k];
                if(a.type!=cgltf_attribute_type_position && a.type!=cgltf_attribute_type_normal)continue;
                if(!a.data||a.data->count!=count||a.data->type!=cgltf_type_vec3)
                    throw std::runtime_error("Malformed glTF morph target");
                // Blender writes sparse targets when only a few vertices move.
                std::vector<float> flat(count*3);
                if(cgltf_accessor_unpack_floats(a.data,flat.data(),flat.size())!=flat.size())
                    throw std::runtime_error("Unreadable glTF morph target");
                auto& dst=a.type==cgltf_attribute_type_position?target.positions:target.normals;
                dst.resize(count);
                for(size_t i=0;i<count;++i){
                    dst[i]=glm::make_vec3(flat.data()+3*i);
                    if(!std::isfinite(dot(dst[i],dst[i])))throw std::runtime_error("Non-finite morph");
                }
            }
            if(!target.positions.empty())targets->push_back(std::move(target));
        }
    }
    void visit(const cgltf_node& node, const mat4& parent, unsigned depth) {
        if (depth > 256) throw std::runtime_error("glTF hierarchy too deep");
        mat4 local(1);
        cgltf_node_transform_local(&node,value_ptr(local));
        const auto world = parent * local;
        if (node.camera && !scene.camera && node.camera->type == cgltf_camera_type_perspective) {
            scene.camera = Viewpoint{vec3(world[3]), unit(-vec3(world[2]),vec3(0,0,-1)),
                                     node.camera->data.perspective.yfov};
        }
        if (node.mesh) {
            if(skin && node.skin!=skin)throw std::runtime_error("Inconsistent character skin");
            for (size_t i=0;i<node.mesh->primitives_count;++i){
                const size_t first=scene.mesh.vertices.size();
                primitive(node.mesh->primitives[i],skin?mat4(1):world);
                readTargets(*node.mesh,node.mesh->primitives[i],first);
            }
        }
        for (size_t i=0;i<node.children_count;++i) visit(*node.children[i],world,depth+1);
    }
};

} // namespace

static StaticScene loadScene(const fs::path& path,TextureProgress progress,SkinBinding* binding,
                             std::vector<SkinTarget>* targets=nullptr, const AssetSource* source=nullptr) {
    Loader loader;
    loader.root.source = source;
    if (!source) loader.root.root = fs::absolute(path).parent_path();
    std::vector<uint8_t> bytes;
    if (source) {
        const auto data = source->read();
        bytes.assign(data.begin(), data.end());
    } else bytes = readFile(path);
    cgltf_options options{};
    options.file.user_data = &loader.root;
    options.file.read = readBuffer;
    options.file.release = [](const cgltf_memory_options*,const cgltf_file_options*,void* p,cgltf_size) { std::free(p); };
    cgltf_data* data{};
    check(cgltf_parse(&options,bytes.data(),bytes.size(),&data),"parse");
    const std::unique_ptr<cgltf_data,decltype(&cgltf_free)> owner(data,cgltf_free);
    loader.progress=std::move(progress);
    for (size_t i=0;i<data->extensions_required_count;++i) {
        const std::string_view name(data->extensions_required[i]);
        if (name != "KHR_materials_unlit" && name != "KHR_texture_transform" &&
            name != "KHR_materials_emissive_strength" && name != "KHR_mesh_quantization")
            throw std::runtime_error("Unsupported required glTF extension: " + std::string(name));
    }
    check(cgltf_load_buffers(&options,data,"scene.gltf"),"load buffers");
    check(cgltf_validate(data),"validate");
    if(binding){
        if(data->skins_count!=1)throw std::runtime_error("Expected one skeleton per character");
        const auto& skin=data->skins[0];
        if(!skin.joints_count||skin.joints_count>64||!skin.inverse_bind_matrices ||
           skin.inverse_bind_matrices->count!=skin.joints_count ||
           skin.inverse_bind_matrices->type!=cgltf_type_mat4)
            throw std::runtime_error("Invalid skeleton or inverse bind matrices");
        loader.skin=&skin;
        loader.targets=targets;
        for(size_t i=0;i<skin.joints_count;++i){
            auto* node=skin.joints[i];
            SkinJoint joint{node->name?node->name:"",mat4(1)};
            if(!cgltf_accessor_read_float(skin.inverse_bind_matrices,i,value_ptr(joint.inverseBind),16))
                throw std::runtime_error("Unreadable inverse bind matrix");
            for(size_t k=0;k<skin.joints_count;++k)
                if(skin.joints[k]==node->parent)joint.parent=int(k);
            binding->push_back(std::move(joint));
        }
    }
    const auto* scene = data->scene ? data->scene : (data->scenes_count ? data->scenes : nullptr);
    if (scene) {
        for (size_t i=0;i<scene->nodes_count;++i) loader.visit(*scene->nodes[i],mat4(1),0);
    } else {
        for (size_t i=0;i<data->nodes_count;++i) {
            if (!data->nodes[i].parent) loader.visit(data->nodes[i],mat4(1),0);
        }
    }
    loader.resolveTextures();
    auto& mesh = loader.scene.mesh;
    if (mesh.parts.empty()) throw std::runtime_error("No drawable glTF triangles");
    if (!loader.boundsSet) {
        mesh.minimum = mesh.maximum = mesh.vertices.front().position;
        for (const auto& v : mesh.vertices) {
            mesh.minimum = glm::min(mesh.minimum,v.position);
            mesh.maximum = glm::max(mesh.maximum,v.position);
        }
    }
    return std::move(loader.scene);
}

StaticScene loadGltf(const fs::path& path,TextureProgress progress) {
    return loadScene(path,std::move(progress),nullptr);
}
StaticScene loadSkinnedGltf(const fs::path& path,SkinBinding& joints,TextureProgress progress,
                           std::vector<SkinTarget>* targets) {
    SkinBinding binding;
    std::vector<SkinTarget> unpacked;
    auto result=loadScene(path,std::move(progress),&binding,targets?&unpacked:nullptr);
    if(targets)*targets=std::move(unpacked);
    joints=std::move(binding);
    return result;
}

void assets::registerScenes(AssetManager& manager) {
    manager.loader<StaticScene>([](const AssetSource& src) {
        auto scene = loadScene({}, {}, nullptr, nullptr, &src);
        const auto& m = scene.mesh;
        size_t size = sizeof(scene) + m.vertices.capacity() * sizeof(Vertex) + m.parts.capacity() * sizeof(DrawRange)
                    + (m.indices.capacity() + m.lodIndices.capacity()) * sizeof(uint32_t)
                    + m.materials.capacity() * sizeof(Material) + m.textures.capacity() * sizeof(Texture);
        for (const auto& tex : m.textures) {
            size += tex.rgba.capacity();
            for (const auto& level : tex.levels) size += level.capacity();
        }
        return Decoded<StaticScene>{std::move(scene), size};
    });
    manager.loader<Texture>([](const AssetSource& src) {
        Texture result;
        result.srgb = true;
        result.name = src.name();
        const auto data = src.read();
        decodePixels({data.begin(), data.end()}, result);
        const auto size = sizeof(result) + result.rgba.capacity();
        return Decoded<Texture>{std::move(result), size};
    });
}

} // namespace be
