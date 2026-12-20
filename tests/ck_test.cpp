// The handle layer's two paths (docs/impl/n1-handles.md H3): CKCreateContext
// gives a reCK2 context behind a CKContext, and a handle reaches its entry by
// its CK_ID through its own context. The CK_ID and names are made up.

#include <cstring>

#include "reck2/ck/context.hpp"
#include "test.hpp"

int main() {
    reck2::test::Suite suite;

    suite.run("CKCreateContext gives a reCK2 context; a handle reaches its entry through m_Context and m_ID",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& vm = reck2::ck::context_of(*ctx);
                  const auto entry = vm.module().new_behavior("Switch");
                  vm.module().behavior_mut(entry)->object_id = 1201;

                  CKBehavior* beh = vm.add_behavior(entry);
                  if (!RECK2_CHECK(t, beh != nullptr)) return;
                  RECK2_CHECK(t, beh->GetID() == 1201);
                  RECK2_CHECK(t, beh->GetCKContext() == ctx);
                  RECK2_CHECK(t, std::strcmp(beh->GetName(), "Switch") == 0);
                  RECK2_CHECK(t, beh->GetClassID() == CKCID_BEHAVIOR);
                  RECK2_CHECK(t, reck2::ck::entry_of(*beh) == reck2::program::Ref(entry));

                  // One handle per CK object: the CK_ID has its handle, and an
                  // object that merely carries the same CK_ID is not it.
                  RECK2_CHECK(t, vm.add_behavior(entry) == nullptr);
                  {
                      CKBehavior stranger(ctx, nullptr);
                      stranger.m_ID = 1201;
                      RECK2_CHECK(t, !reck2::ck::entry_of(stranger));
                  }

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    return suite.finish();
}
