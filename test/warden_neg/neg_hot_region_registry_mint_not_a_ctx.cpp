// Negative-compile test.  This file must fail to compile.
//
// mint_hot_region_registry_handle refuses a type that is not an
// execution context at all.  IsCtx<Ctx> fails before the row check
// is attempted, so the gate refuses more than a context with the wrong
// row.

#include <crucible/warden/Registry.h>

struct NotACtx {};

int main() {
    auto handle = crucible::warden::mint_hot_region_registry_handle(NotACtx{});
    (void)handle;
    return 0;
}
