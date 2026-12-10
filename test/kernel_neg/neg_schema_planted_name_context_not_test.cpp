// Negative-compile test. This file must fail to compile.
//
// The test door of a Sanitized name takes only a context that owns Test.  A
// foreground context of production code plants no name.

#include <crucible/SchemaTable.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

int main() {
    eff::ExecCtx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    const crucible::SanitizedSchemaName planted =
        crucible::mint_planted_schema_name(ctx, crucible::SchemaHash{0x42}, ::fixy::TextView{"aten::mm"});
    return planted.parts().full_size() == 8 ? 0 : 1;
}
