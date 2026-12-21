#pragma once

// The scratch directory of a test process, and the cache root of a test that
// commits to a store.
//
// make_scratch_directory sweeps the trees that ended processes left under the
// temporary directory of the host (the sweep of fixy/os/Fs.h), and then makes
// a temporary directory of the base (the temporary directory).  The end of the
// owner removes its tree.  An abort runs no end, so a test that aborts leaves
// its tree only until the sweep of a later test.  The sweep keeps each tree of
// a live process.  make_scratch_path gives the path of an entry under the
// scratch directory.
//
// open_planned_root opens a directory of a test at its absolute path, as the
// root of a set of the test that plans that path.  So no test opens a
// directory at an absolute path but through the mint of a set.
//
// CacheHome owns a scratch directory, and puts the entry XDG_CACHE_HOME with
// its path into the environment of a program that a test starts (the start of
// a program of fixy/os/Process.h).  The environment of the test process does
// not change.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <utility>

namespace crucible::test {

// The absolute path of an entry under the scratch directory.
using ScratchPath = ::foundation::os::AbsolutePathText<::fixy::kPathBytes>;

// The scratch directory of a test (the comment at the top of this file).  The
// sweep removes only the trees of other processes, so its error makes no
// error of the scratch directory.  The directory comes from the tmp root of a
// root set of the test, and the owner holds a duplicate of that root, so the
// set ends here.
template <::foundation::effects::IsCtx Ctx>
    requires ::fixy::fs::CtxFitsTemporaryDirectoryMint<Ctx> && ::fixy::fs::CtxFitsTestRootSetMint<Ctx>
[[nodiscard]] ::fixy::Result<::fixy::fs::TemporaryDirectory, ::foundation::os::Errno>
make_scratch_directory(Ctx const& ctx) noexcept {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(ctx, ::fixy::fs::RootPlan{});
    static_cast<void>(::fixy::fs::sweep_temporary_directories(ctx, roots.ref()).is_ok());
    return ::fixy::fs::mint_temporary_directory(ctx, roots.ref())
        .map([](::fixy::Linear<::fixy::fs::TemporaryDirectory> owner) noexcept { return std::move(owner).consume(); });
}

// The path of the entry name under the scratch directory: its path, a slash
// and the name.
[[nodiscard]] inline ScratchPath make_scratch_path(::fixy::fs::TemporaryDirectory const& scratch,
                                                   ::fixy::TextView name) noexcept {
    ScratchPath path = ScratchPath::copy_of(scratch.path()).expect("the path of the scratch directory fits a path");
    path.append('/').expect("a path under the scratch directory fits a path");
    path.append(name).expect("a path under the scratch directory fits a path");
    return path;
}

// The directory at the absolute path, with the rights Rights, as a duplicate
// of the root that a set of the test plans at that path.  The set comes from
// the test door of a set, and ctx makes the duplicate, so a context with no
// Test effect opens a directory too.  The set ends at the end of the open,
// and the handle holds a number of its own.  It gives the error of the plan,
// of the open of the root in the mint of the set, or of the duplicate.
template <::fixy::os::RightSet Rights, ::foundation::effects::IsCtx Ctx>
    requires ::fixy::fs::RootRights<Rights> && ::fixy::fs::CtxFitsRootDuplicate<Ctx, Rights, Rights>
[[nodiscard]] ::fixy::Result<::fixy::fs::RootHandle<Rights>, ::foundation::os::Errno>
open_planned_root(Ctx const& ctx, ::fixy::AbsolutePath const& path) noexcept {
    ::fixy::fs::RootPlan plan{};
    CRUCIBLE_TRY(key, plan.add<Rights>(path));
    ::foundation::os::RootSet const roots =
        ::fixy::fs::mint_test_root_set(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}, plan);
    return ::fixy::fs::open_root<Rights>(ctx, roots.ref(), key);
}

// The cache root of a program that a test starts.  A store finds its root
// through XDG_CACHE_HOME, so a test that starts a program that commits puts
// that entry into the environment of the program, and the program never
// writes to the real cache of the machine.  The end of the owner removes the
// scratch directory and its tree.  The process stops when the directory
// cannot be made.
class CacheHome final {
public:
    template <::foundation::effects::IsCtx Ctx>
        requires ::fixy::fs::CtxFitsTemporaryDirectoryMint<Ctx>
    explicit CacheHome(Ctx const& ctx) noexcept
        : scratch_{make_scratch_directory(ctx).expect("the cache root makes its scratch directory")} {}

    CacheHome(CacheHome const&) = delete("one cache root has one owner");
    CacheHome& operator=(CacheHome const&) = delete("one cache root has one owner");

    // The path of the scratch directory, the value of the entry.
    [[nodiscard]] ::fixy::CText path() const& noexcept { return scratch_.path().c_text(); }
    void path() const&& = delete("the path of a temporary cache root dangles at the end of the full expression");

    // Puts the entry XDG_CACHE_HOME with the path of the scratch directory into
    // environment, or gives the refusal of the environment.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::process::EnvironmentError>
    add_to(::fixy::process::ProgramEnvironment& environment) const noexcept {
        return environment.set(::fixy::process::EnvironmentName{"XDG_CACHE_HOME"}, path().view());
    }

private:
    ::fixy::fs::TemporaryDirectory scratch_{};
};

}  // namespace crucible::test
