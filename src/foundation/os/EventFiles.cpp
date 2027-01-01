// The door file of the sleep on event files (foundation/os/EventFiles.h).  It issues each call with the raw
// primitive of foundation/os/Syscall.h, and it opens a watched file through the door of the paths of the
// process (foundation/os/ProcessPath.h).

#include <foundation/os/EventFiles.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Region.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/ProcessPath.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::os {

namespace detail {

// The source of the keys of the calls of this file (SyscallKey of foundation/os/Syscall.h).  The door
// runs below each context, so no mint takes its keys from one.  The class is defined only in this file, so
// only this file makes its keys.  No object of the class exists.
class EventFilesKey final : ::foundation::NoObject<EventFilesKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }

    // The key of the open of a caller path (foundation/os/ProcessPath.h).
    [[nodiscard]] static constexpr ProcessPathKey path_key_() noexcept { return ProcessPathKey{}; }
};

}  // namespace detail

namespace {

using Key = detail::EventFilesKey;

// True in a build with ThreadSanitizer, which keeps a state for each number of the process.
#if defined(__SANITIZE_THREAD__)
inline constexpr bool kIsUnderThreadSanitizer = true;
#else
inline constexpr bool kIsUnderThreadSanitizer = false;
#endif

// The bytes of the text of an event file that one read takes.  memory.events.local has about 80.
inline constexpr std::size_t kEventTextBytes = 256;

// The numbers of the smallest table of the kernel (NR_OPEN_DEFAULT).  A thread with a table of its own gets a copy of
// each file of the process below it, also when the call closes that number.
inline constexpr std::int32_t kCopiedNumbers = 64;

// The numbers of the write end of the pipe and of the set of the kernel.  Neither is 1 or 2, so a report of the
// thread finds a closed number or a file with no writes there, and it goes to the stream of the process.
inline constexpr std::int32_t kWakeWriteEnd = 3;
inline constexpr std::int32_t kEventSet = 4;

// The mark of the read end of the pipe in the set.  The file at a place has the mark place + 1.
inline constexpr std::uint32_t kWakeMark = 0;

// The two ends of a pipe, as the kernel writes them.
struct PipeEnds final {
    std::int32_t read_end = 0;
    std::int32_t write_end = 0;
};

// The address of the first element, which the kernel reads or writes.
template <class Element, std::size_t Count>
[[nodiscard]] void const* address_of(core::FixedArray<Element, Count>& elements) noexcept {
    return first_of_(core::detail::BaseLayerRead{}, elements.view());
}

void close_number(std::int32_t number) noexcept {
    static_cast<void>(raw_syscall(Key::make_<Syscall::close>(), number));
}

// Reads the text of an event file from its start, so the next poll waits for the next change.
[[nodiscard]] core::Result<core::Unit, Errno> read_events(std::int32_t number) noexcept {
    core::FixedArray<char, kEventTextBytes> text{};
    return unit_of(raw_syscall(Key::make_<Syscall::pread>(), number, address_of(text), text.size(), 0));
}

// What a close of a copy of a number does (the copies of the program).
enum class NumberKind : std::uint8_t {
    no_file,
    harmless,
    feels_a_close,
};

// Asks for the type of the file system of a number.  A file that gives none counts as one that feels a close.
[[nodiscard]] NumberKind kind_of_number(std::int32_t number) noexcept {
    core::FixedArray<std::uint64_t, kFileSystemRecordWords> record{};
    return unit_of(raw_syscall(Key::make_<Syscall::fstatfs>(), number, address_of(record)))
        .match(
            [&record](core::Unit) noexcept {
                // The first word of the record is the type.
                FileSystemType const type{record.at(core::StaticIndex<0>{})};
                return is_copy_harmless(type) ? NumberKind::harmless : NumberKind::feels_a_close;
            },
            [](Errno error) noexcept {
                return error == Errno::ebadf ? NumberKind::no_file : NumberKind::feels_a_close;
            });
}

// Gives the file of a number another number of the table, and closes the first one.
[[nodiscard]] core::Result<core::Unit, Errno> move_number(std::int32_t from, std::int32_t to) noexcept {
    core::Result<core::Unit, Errno> const moved =
        unit_of(raw_syscall(Key::make_<Syscall::dup3>(), from, to, kOpenCloseOnExec));
    close_number(from);
    return moved;
}

// Adds a number to the set of the kernel, or removes it.  The kernel reads the record only for an add.
[[nodiscard]] core::Result<core::Unit, Errno> change_set(std::int32_t change, std::int32_t number,
                                                         KernelEventRecord const& record) noexcept {
    return unit_of(
        raw_syscall(Key::make_<Syscall::epoll_ctl>(), kEventSet, change, number, static_cast<void const*>(&record)));
}

// Makes the pipe and the set in the empty table of the thread.  The result is the read end of the pipe.
[[nodiscard]] core::Result<std::int32_t, Errno> make_pipe_and_set() noexcept {
    PipeEnds ends{};
    CRUCIBLE_TRY(piped, unit_of(raw_syscall(Key::make_<Syscall::pipe2>(), static_cast<void const*>(&ends),
                                            kOpenCloseOnExec | kOpenNonBlock)));
    static_cast<void>(piped);
    // The table was empty, so the two ends have the numbers 0 and 1, and later the set has 1 first.
    CRUCIBLE_TRY(moved, move_number(ends.write_end, kWakeWriteEnd));
    static_cast<void>(moved);
    CRUCIBLE_TRY(set, result_of(raw_syscall(Key::make_<Syscall::epoll_create1>(), kSetCloseOnExec)));
    CRUCIBLE_TRY(placed, move_number(core::wrapping_narrow<std::int32_t>(set), kEventSet));
    static_cast<void>(placed);
    CRUCIBLE_TRY(added,
                 change_set(kSetAdd, ends.read_end, KernelEventRecord{.events = kEventBytes, .mark = kWakeMark}));
    static_cast<void>(added);
    return ends.read_end;
}

}  // namespace

core::Result<core::Unit, Errno> EventFiles::start(core::IO /*io*/, core::Block /*block*/) noexcept {
    CRUCIBLE_FATAL_INVARIANT(!has_started());
    if constexpr (kIsUnderThreadSanitizer) return core::err(Errno::eopnotsupp);
    for (std::int32_t number = 0; number < kCopiedNumbers; ++number)
        if (kind_of_number(number) == NumberKind::feels_a_close) return core::err(Errno::ebusy);
    // The range starts behind the numbers that the kernel copies, so this call closes none of them.
    CRUCIBLE_TRY(apart,
                 unit_of(raw_syscall(Key::make_<Syscall::close_range>(), kCopiedNumbers, ~0U, kCloseRangeUnshare)));
    static_cast<void>(apart);
    // Another thread can have opened a file since the first question.
    bool has_kept = false;
    for (std::int32_t number = 0; number < kCopiedNumbers; ++number) {
        NumberKind const kind = kind_of_number(number);
        if (kind == NumberKind::harmless) close_number(number);
        has_kept = has_kept || kind == NumberKind::feels_a_close;
    }
    if (has_kept) return core::err(Errno::ebusy);
    core::Result<std::int32_t, Errno> made = make_pipe_and_set();
    if (made.is_err()) {
        // Each number of the table is one of the failed start.
        static_cast<void>(raw_syscall(Key::make_<Syscall::close_range>(), 0U, ~0U, 0U));
        return core::err(made.err().value_or(Errno::eio));
    }
    wake_read_ = std::move(made).value_or(kNoDescriptor);
    waker_ = EventWaker{.thread = core::wrapping_narrow<std::uint32_t>(raw_syscall(Key::make_<Syscall::gettid>())),
                        .descriptor = core::wrapping_narrow<std::uint32_t>(kWakeWriteEnd)};
    return core::Unit{};
}

core::Result<core::Unit, Errno> EventFiles::add_to_set_(EventPlace place) noexcept {
    KernelEventRecord const record{.events = kEventChange,
                                   .mark = kWakeMark + 1 + core::wrapping_narrow<std::uint32_t>(place.raw())};
    CRUCIBLE_TRY(added, change_set(kSetAdd, files_.at(place), record));
    in_set_.set(place);
    return added;
}

// Makes the set hold the open files of these places and no other file.  A file that the kernel does not add, because
// it has no memory, stays out up to the next sleep.
void EventFiles::change_set_(EventPlaces const& places) noexcept {
    EventPlaces wanted = places;
    wanted.intersect(open_);
    if (wanted == in_set_) return;
    for (EventPlace const place : files_.indices()) {
        if (wanted.test(place) == in_set_.test(place)) continue;
        if (wanted.test(place)) {
            static_cast<void>(add_to_set_(place).is_ok());
        } else {
            static_cast<void>(change_set(kSetRemove, files_.at(place), KernelEventRecord{}).is_ok());
            in_set_.reset(place);
        }
    }
}

core::Result<EventPlace, Errno> EventFiles::watch(core::IO /*io*/, core::Block /*block*/, AbsoluteCText path) noexcept {
    if (!has_started()) return core::err(Errno::ebadf);
    if (count_ == kMostEventFiles) return core::err(Errno::emfile);
    CRUCIBLE_TRY(file, detail::open_absolute_(Key::path_key_(), path, kOpenReadOnly | kOpenCloseOnExec));
    EventPlace const place = EventPlace::mask(count_);
    files_.set(place, file.raw());
    core::Result<core::Unit, Errno> const added =
        read_events(file.raw()).and_then([this, place](core::Unit) noexcept { return add_to_set_(place); });
    if (added.is_err()) {
        close_number(file.raw());
        return core::err(added.err().value_or(Errno::eio));
    }
    open_.set(place);
    ++count_;
    return place;
}

EventSleep EventFiles::sleep(core::Block /*block*/, std::uint64_t nanoseconds, EventPlaces const& places) noexcept {
    CRUCIBLE_FATAL_INVARIANT(has_started());
    change_set_(places);
    constexpr std::uint64_t kMillisecond = 1000000;
    // The kernel takes the time as an int.
    constexpr std::uint64_t kMostMilliseconds = 0x7FFFFFFF;
    std::uint64_t const milliseconds =
        core::min(nanoseconds / kMillisecond + (nanoseconds % kMillisecond != 0 ? 1 : 0), kMostMilliseconds);
    KernelEventRecord record{};
    core::Result<std::uint64_t, Errno> const found =
        result_of(raw_syscall(Key::make_<Syscall::epoll_pwait>(), kEventSet, static_cast<void const*>(&record), 1,
                              milliseconds, static_cast<void const*>(nullptr), sizeof(std::uint64_t)));
    if (found.is_err_and([](Errno error) noexcept { return error != Errno::eintr; }))
        return EventSleep{.end = EventSleepEnd::refused};
    if (!found.is_ok_and([](std::uint64_t events) noexcept { return events != 0; })) return EventSleep{};
    if (record.mark == kWakeMark) {
        core::FixedArray<char, 16> bytes{};
        static_cast<void>(raw_syscall(Key::make_<Syscall::read>(), wake_read_, address_of(bytes), bytes.size()));
        return EventSleep{.end = EventSleepEnd::woken};
    }
    EventPlace const place = EventPlace::check(record.mark - kWakeMark - 1).expect("the mark of a place of a file");
    if (read_events(files_.at(place)).is_ok()) return EventSleep{.place = place, .end = EventSleepEnd::event};
    // The kernel removed the file, and it would tell an event of it at once in each sleep.  The close takes the file
    // out of the set.
    close_number(files_.at(place));
    open_.reset(place);
    in_set_.reset(place);
    return EventSleep{.end = EventSleepEnd::woken};
}

EventFiles::~EventFiles() noexcept {
    if (!has_started()) return;
    for (EventPlace const place : files_.indices())
        if (open_.test(place)) close_number(files_.at(place));
    close_number(wake_read_);
    close_number(kWakeWriteEnd);
    close_number(kEventSet);
}

core::Result<core::Unit, Errno> detail::wake_event_sleeper_(EventWaker waker) noexcept {
    if (waker.thread == 0) return core::err(Errno::esrch);
    CRUCIBLE_TRY(end, open_file_of_table_(Key::path_key_(), TableOfThread{waker.thread}, waker.descriptor));
    char const byte = 1;
    core::Result<core::Unit, Errno> const written =
        unit_of(raw_syscall(Key::make_<Syscall::write>(), end.raw(), static_cast<void const*>(&byte), std::size_t{1}));
    close_number(end.raw());
    return written;
}

}  // namespace foundation::os
