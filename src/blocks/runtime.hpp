#pragma once

class CKContext;

namespace reck2::blocks {

void register_runtime(CKContext& context);
void install_interpreter(CKContext& context);

}  // namespace reck2::blocks
