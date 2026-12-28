#include "Runtime/Plugin.h"
#include <cstring>

#ifndef BE_GUARD_REWARD
#define BE_GUARD_REWARD 10
#endif

namespace {
int dispatch(const BE_Context* ctx,const char* name,double value) {
    if(std::strcmp(name,"take")!=0) return 1;
    auto score=ctx->get(ctx->state,"score")+value*BE_GUARD_REWARD;
    return ctx->set(ctx->state,"score",score) && ctx->emit(ctx->state,"award",score);
}
}
extern "C" BE_PLUGIN_EXPORT const BE_Plugin* bengine_plugin() {
    static const BE_Plugin descriptor{BE_LOGIC_ABI,dispatch};
    return &descriptor;
}
