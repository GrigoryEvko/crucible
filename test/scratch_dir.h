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
// CacheHome owns a scratch directory, and puts the entry XDG_CACHE_HOME with
// its path into the environment of a program that a test starts (the start of
// a program of fixy/os/Process.h).  The environment of the test process does
// not change.

#include <fixy/Core.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Ctx.h>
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
