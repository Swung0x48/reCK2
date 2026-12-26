#include "reck2/blocks/view.hpp"

namespace reck2::blocks {

void take_kernels(std::vector<Kernel>& out, CKObjectDeclaration* declaration, const char* source,
                  std::initializer_list<FunctionPair> pairs) {
    const CKGUID guid = declaration->GetGuid();
    const CKDWORD version = declaration->GetVersion();
    // Making the prototype also fills the tables a source keeps for its
    // function (Test).
    CKBehaviorPrototype* prototype = nullptr;
    if (declaration->GetCreationFunction()(&prototype) == CK_OK && prototype) {
        const auto main = reinterpret_cast<view::BlockFunction>(prototype->GetFunction());
        bool named = false;
        for (const FunctionPair& pair : pairs) {
            named = named || pair.function == main;
            out.push_back({guid, version, pair.function == main ? nullptr : pair.name, pair.own, pair.function, source});
        }
        CKBehaviorPrototype* engines = named ? nullptr : CKGetPrototypeFromGuid(guid);
        if (engines)
            out.push_back({guid, version, nullptr, engines->GetFunction(), main, source});
    }
    delete prototype;
    delete declaration;
}

const Kernel* kernel_of(const std::vector<Kernel>& kernels, CKBEHAVIORFCT function) {
    for (const Kernel& k : kernels)
        if (k.own == function)
            return &k;
    return nullptr;
}

const Kernel* kernel_of(const std::vector<Kernel>& kernels, CKBehavior* block) {
    return kernel_of(kernels, block->GetFunction());
}

}  // namespace reck2::blocks
