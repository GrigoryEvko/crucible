// Negative-compile test.  This file must fail to compile.
//
// The names of a batch go to files whose bytes no door has synced.  A name of such a file would lead to
// bytes that are not on the disk (the steps of fixy/os/DurableBatch.h).
//
// Expected diagnostic: name_each_at has no form for a list of files in the state Open.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/DurableBatch.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Ctx.h>

namespace fs = ::fixy::fs;

fs::OpenFiles<fs::atomicity::Rename, 4> take_files() noexcept;

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(ctx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(ctx, roots.ref()).expect("the set holds the proc root");
    auto named =
        fs::name_each_at(ctx, proc.ref(), take_files(), [](std::size_t) noexcept { return ::fixy::CText{"name"}; });
    return named.size() == 0 ? 0 : 1;
}
