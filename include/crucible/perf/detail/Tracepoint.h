#pragma once

// The numbers of the tracepoints of the running kernel.
//
//   open_events_directory(ctx, roots)
//       the directory of the events of tracefs beneath the sys root of roots,
//       or no value for a process that may not open it
//   read_tracepoint_id(ctx, events, event)
//       the number of the tracepoint event, such as "sched/sched_switch", or no
//       value for a tracepoint that the kernel lacks
//
// The file events/CATEGORY/NAME/id of tracefs holds the number of a tracepoint,
// which the event of the tracepoint takes (mint_tracepoint_event of
// fixy/os/PerfEvent.h).  /sys/kernel/tracing is mode 0700 root, so a process
// that is not root needs CAP_DAC_READ_SEARCH to open it.  Each read judges the
// path with the effective ids and the capabilities of the process, so a
// process whose file holds the capability reads the numbers.

#include <fixy/Core.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/PerfEvent.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf::detail {

// The longest path of an id file beneath the directory of the events.
inline constexpr std::size_t kTracepointPathBytes = 512;

// The most characters of an id file: the digits of a number of 32 bits and the
// newline are 11.
inline constexpr std::size_t kMostIdCharacters = 32;

// The directory of the events, which an open beneath a root gives.
using EventsDirectory = ::fixy::fs::DirectoryHandleOf<::fixy::fs::read_root_rights>;

// A read of a number opens a file and grows a text.
template <class Ctx>
concept CtxFitsTracepointRead = ::foundation::effects::IsCtx<Ctx> && ::fixy::fs::CtxAdmitsFs<Ctx>
                             && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>;

// The directory at path, beneath the root of roots that holds it.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsTracepointRead<Ctx>
[[nodiscard]] ::fixy::Option<EventsDirectory> open_events_directory_at(Ctx const& ctx,
                                                                       ::foundation::os::RootSetRef const& roots,
                                                                       ::fixy::AbsolutePath const& path) noexcept {
    using Rooted = ::fixy::fs::RootedPath<::fixy::fs::read_root_rights>;
    return ::fixy::fs::locate<::fixy::fs::read_root_rights>(roots, path)
        .match([&ctx](Rooted rooted) noexcept { return ::fixy::fs::open_directory_at(ctx, rooted).ok(); },
               [](::foundation::os::RootRefusal) noexcept { return ::fixy::Option<EventsDirectory>{}; });
}

// The directory of the events at the path of tracefs, or at the path of debugfs
// on a host that mounts tracefs only there.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsTracepointRead<Ctx>
[[nodiscard]] ::fixy::Option<EventsDirectory>
open_events_directory(Ctx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept {
    ::fixy::Option<EventsDirectory> events =
        open_events_directory_at(ctx, roots, ::fixy::absolute_path("/sys/kernel/tracing/events"));
    if (events.is_some()) return events;
    return open_events_directory_at(ctx, roots, ::fixy::absolute_path("/sys/kernel/debug/tracing/events"));
}

// The number of the tracepoint event beneath events.  A file that the kernel
// refuses, and a text that is no number, read as a missing tracepoint.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsTracepointRead<Ctx>
[[nodiscard]] ::fixy::Option<::fixy::perf::TracepointId>
read_tracepoint_id(Ctx const& ctx, EventsDirectory const& events, ::fixy::TextView event) noexcept {
    ::foundation::os::PathText<kTracepointPathBytes> path{};
    bool const is_built = path.append(event).is_ok() && path.append(::fixy::CText{"/id"}).is_ok();
    if (!is_built) return ::fixy::none;
    ::fixy::GrowText text = ::fixy::mint_grow_text(kMostIdCharacters);
    if (::fixy::fs::read_whole_at(ctx, ctx.cap().alloc, events.ref(), path.c_text(), text).is_err()) {
        return ::fixy::none;
    }
    return text.with_view([](::fixy::TextView characters) noexcept {
        std::size_t const digits = ::fixy::find(characters, '\n').value_or(characters.size());
        return ::fixy::parse<std::uint32_t>(characters.window(0, digits).value_or(::fixy::TextView{}))
            .ok()
            .and_then([](std::uint32_t number) noexcept -> ::fixy::Option<::fixy::perf::TracepointId> {
                // An Option of an id has the largest number for its empty value
                // (foundation/core/Id.h), and the kernel gives no such number.
                if (number == ::fixy::max_of<std::uint32_t>) return ::fixy::none;
                return ::fixy::some(::fixy::perf::TracepointId{number});
            });
    });
}

}  // namespace crucible::perf::detail
