#include "Runtime/Plugin.h"
#include <cstring>

namespace {
int dispatch(const BE_Context* ctx,const char* name,double value) {
    if(std::strcmp(name,"take")!=0) return 1;
    auto score=ctx->get(ctx->state,"score")+value*10;
    return ctx->set(ctx->state,"score",score) && ctx->emit(ctx->state,"award",score);
}
}
extern "C" BE_PLUGIN_EXPORT const BE_Plugin* bengine_plugin() {
    static const BE_Plugin descriptor{BE_LOGIC_ABI,dispatch};
    return &descriptor;
}
