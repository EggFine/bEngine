// One pass uses the same game grade and display transform as Vulkan.
#define SV_VulkanVertexID SV_VertexID
#ifdef BE_CUSTOM_GRADE
#include "SelectedPost.slang"
#else
#include "Post.slang"
#endif
struct Presentation {
    float4 color : SV_Target0;
    float4 hudless : SV_Target1;
    float4 overlay : SV_Target2;
};
[shader("fragment")]
Presentation finishFrame(float4 position:SV_Position) {
    const float2 uv=position.xy/post.output.xy;
    const float3 scene=toneMain(position).rgb;
    const float4 ui=second.SampleLevel(uv,0);
    Presentation p;
    float4 clean=composeDisplay(scene,0,uv);
    float4 composed=composeDisplay(scene,ui,uv);
    bool deferred=post.render.z>0;
    p.color=deferred?clean:composed;
    p.hudless=deferred?composed:clean;
    // The swapchain blends in encoded space. Preserve linear-light UI luminance.
    p.overlay=deferred?float4(composed.rgb-clean.rgb*(1-ui.a),ui.a):float4(ui.a,0,0,0);
    return p;
}
