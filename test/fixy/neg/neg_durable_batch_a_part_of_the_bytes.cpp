// Negative-compile test.  This file must fail to compile.
//
// The kernel can put a part of the bytes of a file on the disk, or none.  So write_each_synced gives a
// Result for each file, and only a whole end holds a file in the state Synced.  The caller here gives such a
// Result to name_at and reads no fault.
//
// Expected diagnostic: name_at has no form for the Result of a file.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/DurableBatch.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Ctx.h>

namespace fs = ::fixy::fs;

fs::SyncedFiles<fs::atomicity::Rename, 4> take_files() noexcept;

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(ctx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(ctx, roots.ref()).expect("the set holds the proc root");
    fs::SyncedFiles<fs::atomicity::Rename, 4> files = take_files();
    auto named = fs::name_at(ctx, proc.ref(), files.take_last().expect("the batch has a file"), "name");
    return named.is_ok() ? 0 : 1;
}
