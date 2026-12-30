#pragma once

class CKContext;

namespace reck2::snapshot {

void install(CKContext& context);
void configure(CKContext& context, const char* needs);

}  // namespace reck2::snapshot
