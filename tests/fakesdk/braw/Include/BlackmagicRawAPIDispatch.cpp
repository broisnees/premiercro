// Stand-in for the SDK's dispatch: finds libBlackmagicRawAPI.so, dlopens it
// and asks it for the factory. See ../../README.md.
#include "BlackmagicRawAPI.h"

#include <dlfcn.h>
#include <string>

namespace {
typedef IBlackmagicRawFactory *(*CreateFunction)();
IBlackmagicRawFactory *createFrom(const std::string &library)
{
    void *handle = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle)
        return nullptr;
    auto create = reinterpret_cast<CreateFunction>(dlsym(handle, "CreateBlackmagicRawFactoryInstance"));
    return create ? create() : nullptr;
}
}

extern "C" IBlackmagicRawFactory *CreateBlackmagicRawFactoryInstanceFromPath(const char *loadPath)
{
    return createFrom(std::string(loadPath) + "/libBlackmagicRawAPI.so");
}

extern "C" IBlackmagicRawFactory *CreateBlackmagicRawFactoryInstance()
{
    return createFrom("libBlackmagicRawAPI.so");
}
