#pragma once

// The folder that holds one folder for each thread of a process, where the deadline
// watchdog reads the count of the recording thread
// (crucible/warden/PreemptionCounter.h).
//
// The kernel writes /proc/self/task where /proc is the file system of the kernel.  Each
// other folder holds what its writer put into it, and a watchdog cannot tell the two
// apart.  So the class of a path is not enough.  A product names only the folder of its own
// process, and only a context of a test names a planted one.
//
// The one who mounts the file systems of the process is trusted.  A different file system
// at /proc gives the counts of its writer, and this class does not find that out.

#include <fixy/Core.h>
#include <fixy/os/Path.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

namespace crucible::warden {

// A context that can name a planted folder: one of a test.
template <class Ctx>
concept CtxFitsPlantedThreads = ::foundation::effects::IsCtx<Ctx>
                             && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>;

class ThreadFolder final {
public:
    // The folder of the threads of this process in /proc.
    [[nodiscard]] static constexpr ThreadFolder of_this_process() noexcept {
        return ThreadFolder{::fixy::absolute_path("/proc/self/task")};
    }

    // The folder at path, whose counts a test writes.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsPlantedThreads<Ctx>
    [[nodiscard]] static ThreadFolder planted(Ctx const&, ::fixy::AbsolutePath const& path) noexcept {
        return ThreadFolder{path};
    }

    [[nodiscard]] constexpr ::fixy::AbsolutePath const& path() const& noexcept { return path_; }
    void path() const&& = delete("the path of a temporary folder ends at the end of the full expression");

private:
    constexpr explicit ThreadFolder(::fixy::AbsolutePath const& path) noexcept : path_{path} {}

    ::fixy::AbsolutePath path_;
};

}  // namespace crucible::warden
