#include "RHI/Vulkan/Pipeline.hpp"
#include "RHI/Vulkan/RollingShadow.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include "RHI/Vulkan/Vertices.hpp"
#include <array>
#include <fstream>
#include <stdexcept>

namespace be::vulkan {
vk::UniqueShaderModule loadShader(vk::Device device, const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto bytes = static_cast<std::streamoff>(input.tellg());
    if (bytes < 20 || bytes % 4 != 0 || bytes > 16 * 1024 * 1024) {
        throw std::runtime_error("Missing or invalid shader " + file.filename().string());
    }
    std::vector<uint32_t> code(static_cast<size_t>(bytes / 4));
    if (!input.seekg(0).read(reinterpret_cast<char*>(code.data()), bytes) || code[0] != 0x07230203) {
        throw std::runtime_error("Invalid SPIR-V " + file.filename().string());
    }
    return device.createShaderModuleUnique({{}, code.size() * sizeof(uint32_t), code.data()});
}

Pipeline::Pipeline(Context& ctx, vk::Format colorFormat, const std::filesystem::path& shaders,
                   vk::DescriptorSetLayout atlas, vk::DescriptorSetLayout materials, vk::DescriptorSetLayout lighting)
    : format(colorFormat) {
#if defined(BENGINE_SURFACE_VELOCITY)
    writesMotion = materials && (ctx.presentation.active() || ctx.presentation.generationRequested()) &&
                   ctx.samples==vk::SampleCountFlagBits::e1;
#endif
    const auto vert = loadShader(*ctx.device, shaders / (writesMotion ? "Velocity.vertex.spv" :
        materials ? "Model.vertex.spv" : "Scene.vertex.spv"));
    const auto frag = loadShader(*ctx.device, shaders / (writesMotion ?
        (ctx.rayQueries ? "RayVelocity.fragment.spv" : "Velocity.fragment.spv") :
        materials ? (ctx.rayQueries ? "RayModel.fragment.spv" : "Model.fragment.spv") : "Scene.fragment.spv"));
    std::array stages{
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex, *vert, "main"),
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment, *frag, "main")
    };
    const vk::VertexInputBindingDescription binding(0, sizeof(PackedVertex), vk::VertexInputRate::eVertex);
    const auto direction = VertexPacking(ctx.gpu).format();
    const std::array attributes{
        vk::VertexInputAttributeDescription(0, 0, vk::Format::eR32G32B32Sfloat, offsetof(PackedVertex, position)),
        vk::VertexInputAttributeDescription(1, 0, direction, offsetof(PackedVertex, normal)),
        vk::VertexInputAttributeDescription(2, 0, vk::Format::eR32G32B32A32Sfloat, offsetof(PackedVertex, color)),
        vk::VertexInputAttributeDescription(3, 0, vk::Format::eR32G32Sfloat, offsetof(PackedVertex, uv)),
        vk::VertexInputAttributeDescription(4, 0, direction, offsetof(PackedVertex, tangent)),
        vk::VertexInputAttributeDescription(5, 0, vk::Format::eR32G32Sfloat, offsetof(PackedVertex, uv1))
    };
    vk::PipelineVertexInputStateCreateInfo vertex;
    vertex.setVertexBindingDescriptions(binding).setVertexAttributeDescriptions(attributes);
    if (!materials) vertex.vertexAttributeDescriptionCount = 3;
    vk::PipelineInputAssemblyStateCreateInfo assembly({}, vk::PrimitiveTopology::eTriangleList);
    vk::PipelineViewportStateCreateInfo viewport;
    viewport.viewportCount = viewport.scissorCount = 1;
    vk::PipelineRasterizationStateCreateInfo raster;
    raster.lineWidth = 1.0f;
    raster.cullMode = vk::CullModeFlagBits::eNone;
    raster.frontFace = vk::FrontFace::eCounterClockwise;
    raster.polygonMode = vk::PolygonMode::eFill;
    vk::PipelineMultisampleStateCreateInfo msaa({}, ctx.samples);
    vk::PipelineDepthStencilStateCreateInfo depthState({}, true, true,
        ctx.reverseDepth ? vk::CompareOp::eGreaterOrEqual : vk::CompareOp::eLessOrEqual);
    vk::PipelineColorBlendAttachmentState attachment;
    attachment.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                                vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
    vk::PipelineColorBlendStateCreateInfo blend;
    blend.setAttachments(attachment);
    const std::array dynamic{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    vk::PipelineDynamicStateCreateInfo dynamicState({}, dynamic);
    vk::PipelineRenderingCreateInfo rendering;
    const auto sceneFormat = materials ? HdrFormat : format;
    const std::array formats{sceneFormat, MotionFormat};
    std::array writes{attachment,attachment};
    if (writesMotion) {
        rendering.setColorAttachmentFormats(formats);
        blend.setAttachments(writes);
    } else rendering.setColorAttachmentFormats(sceneFormat);
    rendering.depthAttachmentFormat = ctx.depthFormat;
    const vk::PushConstantRange constants(ShaderStages, 0, sizeof(Push));
    vk::PipelineLayoutCreateInfo layoutInfo;
    layoutInfo.setPushConstantRanges(constants);
    // Keep set 0 empty without UI. Reusing the scene layout here would
    // count its entire bindless texture array twice against the device limits.
    vk::UniqueDescriptorSetLayout empty;
    if (materials && !atlas) {
        empty = ctx.device->createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{});
    }
    const std::array descriptors{empty ? *empty : atlas, materials, lighting};
    if (materials) layoutInfo.setSetLayouts(descriptors);
    else if (atlas) layoutInfo.setSetLayouts(atlas);
    layout = ctx.device->createPipelineLayoutUnique(layoutInfo);
    vk::GraphicsPipelineCreateInfo info;
    info.pNext = &rendering;
    info.setStages(stages);
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &msaa;
    info.pDepthStencilState = &depthState;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamicState;
    info.layout = *layout;
    solid = ctx.device->createGraphicsPipelineUnique({}, info).value;
    if(materials){
        // Same vertex shader as the main pass, so both produce identical depth.
        const auto fs=loadShader(*ctx.device,shaders/"Depth.fragment.spv");
        auto depthStages=stages;
        depthStages[1].module=*fs;
        // Depth only: its passes bind no colour attachments.
        vk::PipelineRenderingCreateInfo depthRender;
        depthRender.depthAttachmentFormat=ctx.depthFormat;
        vk::PipelineColorBlendStateCreateInfo quiet;
        // A few units in the last place, plus the surface's own slope, cover
        // the rounding differences of two compilations of one vertex shader.
        auto behind=raster;
        behind.depthBiasEnable=VK_TRUE;
        behind.depthBiasConstantFactor=ctx.reverseDepth?-8.f:8.f;
        behind.depthBiasSlopeFactor=ctx.reverseDepth?-2.f:2.f;
        auto prepass=info;
        prepass.setStages(depthStages);
        prepass.pColorBlendState=&quiet;
        prepass.pRasterizationState=&behind;
        prepass.pNext=&depthRender;
        depth=ctx.device->createGraphicsPipelineUnique({},prepass).value;
    }
    if(materials){
        const auto vs=loadShader(*ctx.device,shaders/"Clouds.vertex.spv");
        const auto fs=loadShader(*ctx.device,shaders/"Clouds.fragment.spv");
        auto skyStages=stages;
        skyStages[0].module=*vs;skyStages[1].module=*fs;
        vk::PipelineVertexInputStateCreateInfo noVertices;
        vk::PipelineDepthStencilStateCreateInfo noDepth;
        vk::PipelineMultisampleStateCreateInfo single({},vk::SampleCountFlagBits::e1);
        vk::PipelineRenderingCreateInfo skyRender;
        skyRender.setColorAttachmentFormats(sceneFormat);
        auto skyBlend=blend;
        skyBlend.setAttachments(attachment);
        auto sky=info;sky.setStages(skyStages);
        sky.pNext=&skyRender;
        sky.pVertexInputState=&noVertices;
        sky.pDepthStencilState=&noDepth;
        sky.pMultisampleState=&single;
        sky.pColorBlendState=&skyBlend;
        atmosphere=ctx.device->createGraphicsPipelineUnique({},sky).value;
    }
#ifdef BENGINE_PLANAR
    if(materials){
        const auto vs=loadShader(*ctx.device,shaders/"Mirror.vertex.spv");
        const auto fs=loadShader(*ctx.device,shaders/"Mirror.fragment.spv");
        auto mirrorStages=stages;
        mirrorStages[0].module=*vs;mirrorStages[1].module=*fs;
        auto mirrorRender=rendering;
        mirrorRender.setColorAttachmentFormats(sceneFormat);
        auto mirrorBlend=blend;mirrorBlend.setAttachments(attachment);
        vk::PipelineMultisampleStateCreateInfo single({},vk::SampleCountFlagBits::e1);
        auto capture=info;
        capture.setStages(mirrorStages);
        const std::array mirrorInputs{attributes[0],attributes[1],attributes[2],attributes[3],attributes[5]};
        auto mirrorVertex=vertex;
        mirrorVertex.setVertexAttributeDescriptions(mirrorInputs);
        capture.pVertexInputState=&mirrorVertex;
        capture.pNext=&mirrorRender;
        capture.pColorBlendState=&mirrorBlend;
        capture.pMultisampleState=&single;
        mirror=ctx.device->createGraphicsPipelineUnique({},capture).value;
    }
#endif
    if (ctx.wireframe) {
        raster.polygonMode = vk::PolygonMode::eLine;
        lines = ctx.device->createGraphicsPipelineUnique({}, info).value;
    }
    if (materials) {
        raster.polygonMode = vk::PolygonMode::eFill;
        // Composite filtered cutout coverage without quantizing thin leaf
        // silhouettes to the number of MSAA samples. Keep per-sample depth.
        attachment.blendEnable = VK_TRUE;
        attachment.srcColorBlendFactor = vk::BlendFactor::eSrcAlpha;
        attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha;
        attachment.srcAlphaBlendFactor = vk::BlendFactor::eOne;
        if (writesMotion) writes.fill(attachment);
        coverage=ctx.device->createGraphicsPipelineUnique({},info).value;
        depthState.depthWriteEnable = VK_FALSE;
        transparent = ctx.device->createGraphicsPipelineUnique({},info).value;
        const auto rainVS=loadShader(*ctx.device,shaders/"Rain.vertex.spv");
        const auto rainFS=loadShader(*ctx.device,shaders/(writesMotion?"RainVelocity.fragment.spv":"Rain.fragment.spv"));
        auto rainStages=stages;
        rainStages[0].module=*rainVS;rainStages[1].module=*rainFS;
        auto streaks=info;streaks.setStages(rainStages);
        vk::PipelineVertexInputStateCreateInfo noData;
        streaks.pVertexInputState=&noData;
        rain=ctx.device->createGraphicsPipelineUnique({},streaks).value;

        const auto vs = loadShader(*ctx.device, shaders / "Sun.vertex.spv");
        const auto fs = loadShader(*ctx.device, shaders / "Sun.fragment.spv");
        stages[0].module = *vs;
        stages[1].module = *fs;
        const std::array depthInputs{attributes[0],attributes[2],attributes[3],attributes[5]};
        vertex.setVertexAttributeDescriptions(depthInputs);
        auto shadowInfo = info;
        vk::PipelineColorBlendStateCreateInfo noColor;
        vk::PipelineRenderingCreateInfo shadowRender;
        shadowRender.depthAttachmentFormat = ctx.depthFormat;
        vk::PipelineMultisampleStateCreateInfo single({},vk::SampleCountFlagBits::e1);
        auto bias = raster;
        bias.depthBiasEnable = VK_TRUE;
        bias.depthBiasConstantFactor = 1.3f;
        bias.depthBiasSlopeFactor = 1.7f;
        // Directional shadows retain the light's conventional projection.
        depthState.depthCompareOp=vk::CompareOp::eLessOrEqual;
        depthState.depthWriteEnable = VK_TRUE;
        shadowInfo.pNext = &shadowRender;
        shadowInfo.pColorBlendState = &noColor;
        shadowInfo.pRasterizationState = &bias;
        shadowInfo.pMultisampleState = &single;
        shadow = ctx.device->createGraphicsPipelineUnique({},shadowInfo).value;
        shadowRender.depthAttachmentFormat = RollingShadow::Format;
        rollingShadow = ctx.device->createGraphicsPipelineUnique({},shadowInfo).value;
    }
    if (atlas) {
        const auto uiVert = loadShader(*ctx.device, shaders / "Overlay.vertex.spv");
        const auto uiFrag = loadShader(*ctx.device, shaders / "Overlay.fragment.spv");
        if (materials) {
            rendering.setColorAttachmentFormats(UiFormat);
            blend.setAttachments(attachment);
            rendering.depthAttachmentFormat = vk::Format::eUndefined;
            msaa.rasterizationSamples = vk::SampleCountFlagBits::e1;
        }
        stages[0].module = *uiVert;
        stages[1].module = *uiFrag;
        vertex = vk::PipelineVertexInputStateCreateInfo{};
        raster.polygonMode = vk::PolygonMode::eFill;
        depthState.depthTestEnable = depthState.depthWriteEnable = VK_FALSE;
        attachment.blendEnable = VK_TRUE;
        attachment.srcColorBlendFactor = attachment.srcAlphaBlendFactor = vk::BlendFactor::eOne;
        attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha;
        overlay = ctx.device->createGraphicsPipelineUnique({}, info).value;
    }
}

} // namespace be::vulkan
