#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define BE_LOGIC_ABI 1u
#ifdef _WIN32
#define BE_PLUGIN_EXPORT __declspec(dllexport)
#else
#define BE_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

// No memory or exceptions cross the module boundary. Host pointers are
// borrowed only during dispatch. Return zero to roll back this event.
typedef struct BE_Context {
    uint32_t abi;
    void* state;
    double (*get)(void*,const char*);
    int (*set)(void*,const char*,double);
    int (*emit)(void*,const char*,double);
} BE_Context;
typedef struct BE_Plugin {
    uint32_t abi;
    int (*dispatch)(const BE_Context*,const char* event,double value);
} BE_Plugin;
typedef const BE_Plugin* (*BE_Query)(void);
#ifdef __cplusplus
}
#endif
