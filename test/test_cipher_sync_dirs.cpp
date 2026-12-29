// Each change of a directory of the Cipher store reaches storage: the store
// syncs the directory that holds each rename and each new directory.  A
// rename that only a sync of another directory follows, or a new directory
// that no sync of its parent follows, can go away in a power loss.  The store
// then loses an entry that it reported as stored.
//
// The test runs an open, a store and a persist of session events in a child
// that the parent traces through the traced child door of fixy/os/Process.h.
// It records each mkdirat, renameat, renameat2 and linkat that succeeds, with the
// directory that holds its new entry, and each fsync that succeeds, with the
// path of its descriptor.  The check: each change has a later fsync of the
// directory that holds it.  The store syncs a directory with fsync and a file
// with fdatasync, so the sync of a file is no sync of a directory here.
//
// The door past a damaged log (Cipher::open_past_damage) runs in a traced child
// too.  The first case reads the order of its calls: the rights, the bytes and
// the sync of the new log, its entry, the sync of the root, the exchange of the
// two names, and the sync of the root again.  The next cases use the stops.  A
// child that ends before a call shows what a stop leaves there.  A commit of the
// parent between two calls is the commit of a second process at that moment.
//
// A host that refuses ptrace gives a skip.

#include "cipher_root.h"
#include "cipher_session_log.h"
#include "cipher_store_files.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <foundation/Quarantine.h>
#include <foundation/os/PathText.h>

#include "scratch_dir.h"

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[trace-directory-sync]: the trace shows the directory of each sync of the Cipher store")
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

namespace fp = ::fixy::process;

// A change of a directory, or a sync of a directory.
enum class EventKind : int {
    change,
    sync
};

// One event of the trace: the directory that holds the new entry of a
// change, or the directory of a sync.
struct TraceEvent {
    EventKind kind = EventKind::change;
    char path[512] = {};
};

// The events of a trace, in the order of the system calls.
struct TraceLog {
    TraceEvent events[512] = {};
    int count = 0;
    bool is_full = false;
};

// The result of a traced store that the host does not let the parent trace.
constexpr int kTraceRefused = 2;

// The longest time that the traced store takes.
constexpr fp::WaitLimit kTraceLimit{120000};

void push_event(TraceLog& log, EventKind kind, const char* path) {
    if (log.count == static_cast<int>(sizeof log.events / sizeof log.events[0])) {
        log.is_full = true;
        return;
    }
    TraceEvent& event = log.events[log.count];
    event.kind = kind;
    std::snprintf(event.path, sizeof event.path, "%s", path);
    ++log.count;
}

// Reads the text at address in the child into out, with a zero at its end.
// False when the text does not read or does not fit.
bool read_child_text(fp::SyscallStop const& stop, std::uint64_t address, char* out, std::size_t capacity) {
    fixy::FixedText<511> text{};
    if (stop.read_text(fp::ChildAddress{address}, text).is_err() || text.size() >= capacity) return false;
    std::size_t at = 0;
    for (char const character : text) {
        out[at++] = character;
    }
    out[at] = '\0';
    return true;
}

// The path of a descriptor of the child, or of its current directory for
// AT_FDCWD.  False when the link does not read.
bool read_child_descriptor_path(fp::ProcessId child, int descriptor, char* out, std::size_t capacity) {
    char link[64] = {};
    if (descriptor == AT_FDCWD) {
        std::snprintf(link, sizeof link, "/proc/%u/cwd", static_cast<unsigned>(child));
    } else {
        std::snprintf(link, sizeof link, "/proc/%u/fd/%d", static_cast<unsigned>(child), descriptor);
    }
    const ssize_t length = ::readlink(link, out, capacity - 1);
    if (length <= 0) return false;
    out[length] = '\0';
    return true;
}

// The directory that holds the entry name under the directory base.  A path
// that does not fit out gives the empty text, which names no directory.
void parent_of_entry(const char* base, const char* name, char* out, std::size_t capacity) {
    const std::size_t base_length = name[0] == '/' ? 0 : std::strlen(base);
    const std::size_t name_length = std::strlen(name);
    if (base_length + 1 + name_length + 1 > capacity) {
        out[0] = '\0';
        return;
    }
    std::memcpy(out, base, base_length);
    std::size_t length = base_length;
    if (base_length != 0) out[length++] = '/';
    std::memcpy(out + length, name, name_length + 1);
    length += name_length;
    while (length > 1 && out[length - 1] == '/')
        out[--length] = '\0';
    char* const slash = std::strrchr(out, '/');
    if (slash == out) {
        out[1] = '\0';
    } else if (slash != nullptr) {
        *slash = '\0';
    }
}

// The descriptor in a word of a system call.  A descriptor is an int, so the
// low 32 bits hold it, also for AT_FDCWD.
int descriptor_of(std::uint64_t word) { return static_cast<int>(static_cast<std::uint32_t>(word)); }

// True when the call makes a new entry in a directory.  dir_word and
// name_word name the descriptor and the path of the new entry.
bool is_change_call(fp::SyscallEntry const& entry, std::uint64_t& dir_word, std::uint64_t& name_word) {
    const fp::SyscallNumber number = entry.number();
    if (number == fp::SyscallNumber{__NR_mkdirat}) {
        dir_word = entry.argument(fp::SyscallArgument::first);
        name_word = entry.argument(fp::SyscallArgument::second);
        return true;
    }
    // A link of a durable file makes its entry as a rename does, with the
    // directory and the name in the same words.
    bool is_rename = number == fp::SyscallNumber{__NR_renameat2} || number == fp::SyscallNumber{__NR_linkat};
#if defined(__NR_renameat)
    is_rename = is_rename || number == fp::SyscallNumber{__NR_renameat};
#endif
    if (is_rename) {
        dir_word = entry.argument(fp::SyscallArgument::third);
        name_word = entry.argument(fp::SyscallArgument::fourth);
        return true;
    }
    return false;
}

// The event of the last entry stop, which its exit stop records when the
// call succeeds.
struct PendingEvent {
    bool has_event = false;
    EventKind kind = EventKind::change;
    char path[512] = {};
};

// Makes the pending event of an entry stop: an entry of a change or of an
// fsync.
void record_entry(fp::SyscallStop const& stop, fp::SyscallEntry const& entry, PendingEvent& pending) {
    pending.has_event = false;
    std::uint64_t dir_word = 0;
    std::uint64_t name_word = 0;
    if (is_change_call(entry, dir_word, name_word)) {
        char base[512] = {};
        char name[512] = {};
        pending.has_event = read_child_descriptor_path(stop.child(), descriptor_of(dir_word), base, sizeof base)
                         && read_child_text(stop, name_word, name, sizeof name);
        if (pending.has_event) parent_of_entry(base, name, pending.path, sizeof pending.path);
        pending.kind = EventKind::change;
    } else if (entry.number() == fp::SyscallNumber{__NR_fsync}) {
        pending.has_event = read_child_descriptor_path(
            stop.child(), descriptor_of(entry.argument(fp::SyscallArgument::first)), pending.path, sizeof pending.path);
        pending.kind = EventKind::sync;
    }
}

// Records the event of the stop: an entry of a change or of an fsync makes
// the pending event, and the exit of a call that succeeds records it.
void record_stop(fp::SyscallStop const& stop, PendingEvent& pending, TraceLog& log) {
    stop.match([&stop, &pending](fp::SyscallEntry const& entry) noexcept { record_entry(stop, entry, pending); },
               [&pending, &log](fp::SyscallExit const& exit) noexcept {
                   if (pending.has_event && exit.result() == 0) push_event(log, pending.kind, pending.path);
                   pending.has_event = false;
               });
}

// Runs body in a traced child, and records its changes and syncs in log.
// Gives 0 when the child ends with no error, kTraceRefused when the host
// refuses the trace, and 1 for each other failure.  The tracer reads the
// memory and the descriptors of the child, so the child is readable.
template <class Body>
int trace_child(fixy::TestRunnerCtx const& test, Body& body, TraceLog& log) {
    fixy::Result<fp::TracedChild, foundation::os::Errno> started =
        fp::spawn_traced_child(test, fp::TracedMemory::readable, [&test, &body]() noexcept {
            fp::exit_now(test, static_cast<std::uint8_t>(body() ? 0 : 1));
        });
    if (started.is_err()) {
        return started.err().value_or(foundation::os::Errno::eio) == foundation::os::Errno::eperm ? kTraceRefused : 1;
    }
    PendingEvent pending{};
    fixy::Result<fp::ChildReport, foundation::os::Errno> traced =
        fp::trace_within(std::move(started).expect("the test above found the child"), kTraceLimit,
                         [&pending, &log](fp::SyscallStop const& stop) noexcept { record_stop(stop, pending, log); });
    return traced.match([](fp::ChildReport const& report) noexcept { return report.is_exit_with(0) ? 0 : 1; },
                        [](foundation::os::Errno const&) noexcept { return 1; });
}

// The index of the first change that no later sync of its directory
// follows, or -1.  Complexity: quadratic in the count of events.
int first_unsynced_change(const TraceLog& log) {
    for (int change = 0; change < log.count; ++change) {
        if (log.events[change].kind != EventKind::change) continue;
        bool is_synced = false;
        for (int later = change + 1; later < log.count && !is_synced; ++later) {
            is_synced = log.events[later].kind == EventKind::sync
                     && std::strcmp(log.events[later].path, log.events[change].path) == 0;
        }
        if (!is_synced) return change;
    }
    return -1;
}

// The count of the changes of the trace.
int change_count(const TraceLog& log) {
    int count = 0;
    for (int index = 0; index < log.count; ++index) {
        if (log.events[index].kind == EventKind::change) ++count;
    }
    return count;
}

// Prints the trace, for a failure.
void print_trace(const TraceLog& log) {
    for (int index = 0; index < log.count; ++index) {
        std::fprintf(stderr, "  %s %s\n", log.events[index].kind == EventKind::change ? "change" : "sync  ",
                     log.events[index].path);
    }
}

// A call of the door past a damaged log (set_log_aside_at of fixy/os/DirectoryLock.h).
enum class DoorCall : std::uint8_t {
    other,
    take_owner,
    take_permissions,
    write_bytes,
    sync_data,
    make_entry,
    sync_directory,
    exchange_names,
    replace_entry,
    remove_entry,
    // The make of the directory of the objects, the first call of the open
    // after the door.
    make_directory,
    // The open of an entry, the first call of each look of the door.
    look_at_entry,
};

// The call of an entry stop.  A write to one of the three standard descriptors
// is a report and no call of the door.
DoorCall door_call_of(fp::SyscallEntry const& entry) {
    const fp::SyscallNumber number = entry.number();
    if (number == fp::SyscallNumber{__NR_fchown}) return DoorCall::take_owner;
    if (number == fp::SyscallNumber{__NR_fchmod}) return DoorCall::take_permissions;
    if (number == fp::SyscallNumber{__NR_fdatasync}) return DoorCall::sync_data;
    if (number == fp::SyscallNumber{__NR_linkat}) return DoorCall::make_entry;
    if (number == fp::SyscallNumber{__NR_fsync}) return DoorCall::sync_directory;
    if (number == fp::SyscallNumber{__NR_unlinkat}) return DoorCall::remove_entry;
    if (number == fp::SyscallNumber{__NR_mkdirat}) return DoorCall::make_directory;
    if (number == fp::SyscallNumber{__NR_openat2}) return DoorCall::look_at_entry;
#if defined(__NR_renameat)
    if (number == fp::SyscallNumber{__NR_renameat}) return DoorCall::replace_entry;
#endif
    if (number == fp::SyscallNumber{__NR_renameat2}) {
        const bool is_exchange = entry.argument(fp::SyscallArgument::fifth) == RENAME_EXCHANGE;
        return is_exchange ? DoorCall::exchange_names : DoorCall::make_entry;
    }
    const bool is_write = number == fp::SyscallNumber{__NR_write};
    return is_write && descriptor_of(entry.argument(fp::SyscallArgument::first)) > STDERR_FILENO ? DoorCall::write_bytes
                                                                                                 : DoorCall::other;
}

// The count of the bytes that a call reads from a file at an offset, or zero for
// another call.
std::uint64_t bytes_read_by(fp::SyscallEntry const& entry) {
    return entry.number() == fp::SyscallNumber{__NR_pread64} ? entry.argument(fp::SyscallArgument::third) : 0;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

namespace fs = ::fixy::fs;
using crucible::Cipher;
using crucible::test::damage_of;
using crucible::test::hash_of;
using crucible::test::kSmallRecord;
using crucible::test::kTest;
using crucible::test::make_damaged_store;
using crucible::test::open_directory;
using crucible::test::open_past;
using crucible::test::open_store;
using crucible::test::put_bytes;
using crucible::test::read_bytes;
using crucible::test::record_at;
using crucible::test::StoreBytes;
using foundation::os::Visit;

// The calls of the door in a traced child that passed, in order.  A write in
// parts counts one time.
using DoorCalls = fixy::FixedList<DoorCall, 64>;

// The names of a damaged log whose damage is in the record of the second commit.
constexpr fixy::CText kFirstName{"log.damaged-0000000000000034-00"};
constexpr fixy::CText kSecondName{"log.damaged-0000000000000034-01"};

// The exit code of a child whose door gives reason, or the code zero of a door
// that opened the store.
[[nodiscard]] constexpr std::uint8_t code_of(Cipher::OpenError reason) {
    return fixy::saturating_narrow<std::uint8_t>(1U + std::to_underlying(reason));
}

// A traced child that opens the store name under scratch past damage, and ends with the
// code of the result.
[[nodiscard]] fp::TracedChild start_door(fs::TemporaryDirectory const& scratch, fixy::TextView name,
                                         crucible::cipher::DamagedLog const& damage) {
    return fp::spawn_traced_child(kTest, fp::TracedMemory::readable,
                                  [&scratch, name, &damage]() noexcept {
                                      const crucible::CipherOpenResult opened = open_past(scratch, name, damage);
                                      fp::exit_now(kTest, opened.match([](Cipher const&) { return std::uint8_t{0}; },
                                                                       [](Cipher::OpenRefusal const& refusal) {
                                                                           return code_of(refusal.reason());
                                                                       }));
                                  })
        .expect("the host traces the child");
}

// The state of the trace of a door between two stops: the call that runs, the last
// call that passed, and the count of the calls.
struct DoorTrace {
    DoorCall entered = DoorCall::other;
    DoorCall last_passed = DoorCall::other;
    std::size_t count = 0;
};

// Puts the call that ended with result into calls when it passed.
void record_door_exit(DoorTrace& trace, std::int64_t result, DoorCalls& calls) {
    // The directory of the objects is there, so its make gives eexist.
    const bool is_passed =
        trace.entered == DoorCall::make_directory || (trace.entered != DoorCall::other && result >= 0);
    const bool is_part = trace.entered == DoorCall::write_bytes && trace.last_passed == DoorCall::write_bytes;
    if (is_passed && !is_part) CRUCIBLE_TEST_ASSERT(kTest, calls.append(trace.entered).is_ok());
    if (is_passed) trace.last_passed = trace.entered;
    trace.entered = DoorCall::other;
}

// Opens the store name under scratch past damage in a traced child.  It puts each
// call of the door that passed, and the make of the directory of the objects
// behind them, into calls.  It gives each entry of such a call to
// on_call(call, count), where count is the count of the entries before it.  With
// Visit::stop, on_call ends the child, and the call does not run.  A look of the door
// goes to on_call too, with the same count, and it stands in no list.
template <class OnCall>
[[nodiscard]] fixy::Result<fp::ChildReport, foundation::os::Errno>
trace_door(fs::TemporaryDirectory const& scratch, fixy::TextView name, crucible::cipher::DamagedLog const& damage,
           DoorCalls& calls, OnCall const& on_call) {
    DoorTrace trace{};
    return fp::trace_within(start_door(scratch, name, damage), kTraceLimit, [&](fp::SyscallStop const& stop) noexcept {
        return stop.match(
            [&](fp::SyscallEntry const& entry) noexcept {
                const DoorCall call = door_call_of(entry);
                trace.entered = call == DoorCall::look_at_entry ? DoorCall::other : call;
                if (call == DoorCall::other) return Visit::proceed;
                const Visit answer = on_call(call, trace.count);
                if (call != DoorCall::look_at_entry) ++trace.count;
                return answer;
            },
            [&](fp::SyscallExit const& exit) noexcept {
                record_door_exit(trace, exit.result(), calls);
                return Visit::proceed;
            });
    });
}

// True when the traced child ended with code.
[[nodiscard]] bool is_ended_with(fixy::Result<fp::ChildReport, foundation::os::Errno> const& traced,
                                 std::uint8_t code) {
    return traced.is_ok_and([code](fp::ChildReport const& report) noexcept { return report.is_exit_with(code); });
}

// True when the file name under dir holds bytes.
[[nodiscard]] bool holds_bytes(fs::DirectoryHandle const& dir, fixy::CText name, StoreBytes const& bytes) {
    const StoreBytes held = read_bytes(dir, name);
    return fixy::equal(held.view(), bytes.view());
}

[[nodiscard]] bool has_entry(fs::DirectoryHandle const& dir, fixy::CText name) {
    return fs::has_entry_at(kTest, dir.ref(), name).value_or(false);
}

// The permission bits of the log under dir.
[[nodiscard]] fs::FilePermissions log_permissions(fs::DirectoryHandle const& dir) {
    return fs::file_status_at(kTest, dir.ref(), "log").expect("the test reads the status of the log").permissions;
}

// The calls of the door in their order.  The new log has the rights of the old
// one before its first byte, and it is on the disk with its entry before the
// exchange.  The root syncs again after the exchange.  The door removes no entry
// and replaces none.
void test_the_order_of_the_door(fs::TemporaryDirectory const& scratch) {
    const StoreBytes damaged = make_damaged_store(scratch, "order", "order", record_at(2) + 4, std::byte{'7'});
    const fs::DirectoryHandle dir = open_directory(scratch, "order");
    const fs::FilePermissions permissions = log_permissions(dir);
    DoorCalls calls{};
    const auto traced = trace_door(scratch, "order", damage_of(scratch, "order"), calls,
                                   [](DoorCall, std::size_t) { return Visit::proceed; });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(traced, 0));
    const fixy::FixedArray<DoorCall, 9> steps{
        DoorCall::take_owner,     DoorCall::take_permissions, DoorCall::write_bytes,
        DoorCall::sync_data,      DoorCall::make_entry,       DoorCall::sync_directory,
        DoorCall::exchange_names, DoorCall::sync_directory,   DoorCall::make_directory};
    CRUCIBLE_TEST_ASSERT(
        kTest, calls.size() >= steps.size()
                   && fixy::equal(calls.view().window(0, steps.size()).expect("the calls are long"), steps.view()));
    for (const DoorCall call : calls) {
        CRUCIBLE_TEST_ASSERT(kTest, call != DoorCall::remove_entry && call != DoorCall::replace_entry);
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_bytes(dir, kFirstName, damaged) && log_permissions(dir) == permissions);
}

// A stop before each call of the door leaves the damaged log or the whole new log
// at the name of the log.  Before the exchange, a file at a second name is a copy
// of the whole records and not the damaged log.  The next open goes on from each
// stop, and the damaged log then has a second name with each byte.
void test_a_stop_before_each_call(fs::TemporaryDirectory const& scratch) {
    constexpr std::size_t kCallsToExchange = 6;
    for (std::size_t stop_at = 0; stop_at <= kCallsToExchange + 1; ++stop_at) {
        foundation::os::PathText<64> name{};
        name.append(fixy::TextView{"stop-"}).expect("the name of the store fits");
        name.append_hex<2>(stop_at).expect("the name of the store fits");
        const fixy::TextView store = name.c_text().view();
        const StoreBytes damaged = make_damaged_store(scratch, store, name.c_text(), record_at(2) + 4, std::byte{'7'});
        DoorCalls calls{};
        const auto traced =
            trace_door(scratch, store, damage_of(scratch, store), calls, [stop_at](DoorCall call, std::size_t count) {
                return call != DoorCall::look_at_entry && count == stop_at ? Visit::stop : Visit::proceed;
            });
        CRUCIBLE_TEST_ASSERT(kTest, traced.is_ok_and([](fp::ChildReport const& report) noexcept {
            return report.is_signaled_by(fp::kLimitSignal);
        }));
        const fs::DirectoryHandle dir = open_directory(scratch, name.c_text());
        const bool is_exchanged = stop_at > kCallsToExchange;
        const bool has_copy = !is_exchanged && has_entry(dir, kFirstName);
        CRUCIBLE_TEST_ASSERT(kTest, holds_bytes(dir, is_exchanged ? kFirstName : fixy::CText{"log"}, damaged));
        CRUCIBLE_TEST_ASSERT(kTest, !has_copy || !holds_bytes(dir, kFirstName, damaged));
        if (!is_exchanged) {
            CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, store, damage_of(scratch, store)).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, holds_bytes(dir, has_copy ? kSecondName : kFirstName, damaged));
        }
        CRUCIBLE_TEST_ASSERT(kTest, open_store(scratch, store).head() == hash_of(5));
    }
}

// Appends the record of the sixth commit to the log under dir, as a process does that
// does not take the lock of the store.
void append_with_no_lock(fs::DirectoryHandle const& dir) {
    foundation::os::PathText<32> line{};
    line.append(fixy::TextView{"6,"}).expect("the record fits its text");
    line.append_hex<16>(hash_of(6).raw()).expect("the record fits its text");
    line.append(fixy::TextView{",6"}).expect("the record fits its text");
    CRUCIBLE_TEST_ASSERT(kTest, fs::mint_framed_log_at(kTest, dir.ref(), "log")
                                    .and_then([&line](fs::FramedLog log) noexcept {
                                        return fs::append_frame(kTest, std::move(log), line.c_text().view());
                                    })
                                    .map([](fs::FramedLog log) noexcept {
                                        fs::close_framed_log(kTest, std::move(log));
                                        return fixy::Unit{};
                                    })
                                    .is_ok());
}

// True when bytes start with the bytes of damaged and hold one more record.
[[nodiscard]] bool holds_one_more_record(StoreBytes const& bytes, StoreBytes const& damaged) {
    return bytes.size() == damaged.size() + kSmallRecord
        && fixy::equal(bytes.view().window(0, damaged.size()).expect("the file is longer"), damaged.view());
}

// A process that does not take the lock writes a commit after the read of the door
// and before its last look.  The door refuses, the log keeps the commit, and no file
// stays at a second name.
void test_a_write_before_the_exchange(fs::TemporaryDirectory const& scratch) {
    const StoreBytes damaged = make_damaged_store(scratch, "before", "before", record_at(2) + 4, std::byte{'7'});
    const fs::DirectoryHandle dir = open_directory(scratch, "before");
    DoorCalls calls{};
    const auto traced =
        trace_door(scratch, "before", damage_of(scratch, "before"), calls, [&dir](DoorCall call, std::size_t) {
            if (call == DoorCall::make_entry) append_with_no_lock(dir);
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(traced, code_of(Cipher::OpenError::log_changed)));
    CRUCIBLE_TEST_ASSERT(kTest, holds_one_more_record(read_bytes(dir, "log"), damaged) && !has_entry(dir, kFirstName));
    const Cipher opened = open_past(scratch, "before", damage_of(scratch, "before")).expect("the next call passes");
    CRUCIBLE_TEST_ASSERT(kTest, opened.head() == hash_of(6));
}

// Another file takes the name of the log after the read of the door and before its last
// look.  The new log is then the only log with the whole records, so it stays at the
// second name, and the report names it.
void test_another_log_before_the_exchange(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "other", "other", record_at(2) + 4, std::byte{'7'}));
    const fs::DirectoryHandle dir = open_directory(scratch, "other");
    const StoreBytes other =
        fixy::mint_heap_array(kTest.cap().alloc, fixy::HeapCount<std::byte>::constant<300>(), std::byte{'x'});
    DoorCalls calls{};
    const auto traced =
        trace_door(scratch, "other", damage_of(scratch, "other"), calls, [&dir, &other](DoorCall call, std::size_t) {
            if (call == DoorCall::make_entry) put_bytes(dir, "log", other.view());
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(traced, code_of(Cipher::OpenError::log_changed)));
    CRUCIBLE_TEST_ASSERT(kTest, traced.is_ok_and([](fp::ChildReport const& report) noexcept {
        return fixy::find(report.output(), kFirstName.view()).is_some();
    }));
    CRUCIBLE_TEST_ASSERT(kTest, holds_bytes(dir, "log", other) && read_bytes(dir, kFirstName).size() == record_at(5));
}

// True when the report of the traced child names the file at the first second name.
[[nodiscard]] bool names_second_file(fixy::Result<fp::ChildReport, foundation::os::Errno> const& traced) {
    return traced.is_ok_and([](fp::ChildReport const& report) noexcept {
        return fixy::find(report.output(), kFirstName.view()).is_some();
    });
}

// A person moves the log away before the last look of the door.  The look fails, the
// new log is then the only log with the whole records, and the report names it.
void test_no_log_before_the_exchange(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "gone", "gone", record_at(2) + 4, std::byte{'7'}));
    const fs::DirectoryHandle dir = open_directory(scratch, "gone");
    DoorCalls calls{};
    const auto traced =
        trace_door(scratch, "gone", damage_of(scratch, "gone"), calls, [&dir](DoorCall call, std::size_t) {
            if (call == DoorCall::make_entry) {
                CRUCIBLE_TEST_ASSERT(kTest, fs::unlink_at(kTest, dir.ref(), "log").is_ok());
            }
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(traced, code_of(Cipher::OpenError::log_changed)));
    CRUCIBLE_TEST_ASSERT(kTest, names_second_file(traced) && read_bytes(dir, kFirstName).size() == record_at(5));
}

// The log grew before the last look, so the door removes its new log.  The removal
// fails, because a directory took the name.  The report then names that entry.
void test_a_removal_that_fails(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "stuck", "stuck", record_at(2) + 4, std::byte{'7'}));
    const fs::DirectoryHandle dir = open_directory(scratch, "stuck");
    DoorCalls calls{};
    const auto traced =
        trace_door(scratch, "stuck", damage_of(scratch, "stuck"), calls, [&dir](DoorCall call, std::size_t) {
            if (call == DoorCall::make_entry) append_with_no_lock(dir);
            if (call == DoorCall::remove_entry) {
                CRUCIBLE_TEST_ASSERT(kTest, fs::unlink_at(kTest, dir.ref(), kFirstName).is_ok()
                                                && fs::make_directory_at(kTest, dir.ref(), kFirstName).is_ok());
            }
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(traced, code_of(Cipher::OpenError::log_changed)));
    CRUCIBLE_TEST_ASSERT(kTest, names_second_file(traced) && has_entry(dir, kFirstName));
}

// A person removes the file that came out of the exchange before the look at it.  The
// door cannot tell if that file held a commit, so it does not open the store.
void test_a_failed_look_after_the_exchange(fs::TemporaryDirectory const& scratch) {
    const StoreBytes damaged = make_damaged_store(scratch, "look", "look", record_at(2) + 4, std::byte{'7'});
    const fs::DirectoryHandle dir = open_directory(scratch, "look");
    DoorCalls calls{};
    bool is_removed = false;
    const auto traced = trace_door(scratch, "look", damage_of(scratch, "look"), calls, [&](DoorCall call, std::size_t) {
        const bool is_exchanged = calls.size() != 0 && calls.view().contains(DoorCall::exchange_names);
        if (call == DoorCall::look_at_entry && is_exchanged && !is_removed) {
            is_removed = holds_bytes(dir, kFirstName, damaged) && fs::unlink_at(kTest, dir.ref(), kFirstName).is_ok();
        }
        return Visit::proceed;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_removed && names_second_file(traced)
                                    && is_ended_with(traced, code_of(Cipher::OpenError::log_changed_in_exchange)));
}

// Takes each permission of the group and of the others from the log under dir.
void close_the_log(fs::DirectoryHandle const& dir) {
    using AppendMode = fixy::atom::fs::mode<fs::open_mode::WriteAppend>;
    fs::FileStatus wanted = fs::file_status_at(kTest, dir.ref(), "log").expect("the test reads the status of the log");
    CRUCIBLE_TEST_ASSERT(kTest, wanted.permissions != fs::FilePermissions{0600U});
    wanted.permissions = fs::FilePermissions{0600U};
    fs::FileOf<AppendMode> const log =
        fs::mint_file_at<AppendMode>(kTest, dir.ref(), "log").expect("the test opens the log").consume();
    CRUCIBLE_TEST_ASSERT(kTest, fs::set_file_rights(kTest, log.ref(), wanted).is_ok());
}

// A person changes the mode of the log while the door runs.  The new log has the mode
// that the door read, so the change must not get lost.  Before the exchange, the door
// refuses and removes its new log.  In the exchange, the report names the second file.
void test_a_change_of_the_rights(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "mode", "mode", record_at(2) + 4, std::byte{'7'}));
    const fs::DirectoryHandle dir = open_directory(scratch, "mode");
    DoorCalls calls{};
    const auto before =
        trace_door(scratch, "mode", damage_of(scratch, "mode"), calls, [&dir](DoorCall call, std::size_t) {
            if (call == DoorCall::make_entry) close_the_log(dir);
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(before, code_of(Cipher::OpenError::log_changed)));
    CRUCIBLE_TEST_ASSERT(kTest, !has_entry(dir, kFirstName) && log_permissions(dir) == fs::FilePermissions{0600U});

    static_cast<void>(make_damaged_store(scratch, "late", "late", record_at(2) + 4, std::byte{'7'}));
    const fs::DirectoryHandle late = open_directory(scratch, "late");
    DoorCalls late_calls{};
    const auto in_exchange =
        trace_door(scratch, "late", damage_of(scratch, "late"), late_calls, [&late](DoorCall call, std::size_t) {
            if (call == DoorCall::exchange_names) close_the_log(late);
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(in_exchange, code_of(Cipher::OpenError::log_changed_in_exchange))
                                    && names_second_file(in_exchange));
}

// The count of the bytes that a plain open of the damaged store name under scratch
// reads from its files, as its calls ask for them.
[[nodiscard]] std::uint64_t bytes_of_refused_open(fs::TemporaryDirectory const& scratch, fixy::TextView name) {
    fp::TracedChild child = fp::spawn_traced_child(kTest, fp::TracedMemory::readable, [&scratch, name]() noexcept {
                                const crucible::CipherOpenResult opened = crucible::test::open_result(scratch, name);
                                fp::exit_now(kTest, opened.is_err() ? std::uint8_t{0} : std::uint8_t{1});
                            }).expect("the host traces the child");
    std::uint64_t count = 0;
    const auto traced = fp::trace_within(std::move(child), kTraceLimit, [&count](fp::SyscallStop const& stop) noexcept {
        stop.match([&count](fp::SyscallEntry const& entry) noexcept { count += bytes_read_by(entry); },
                   [](fp::SyscallExit const&) noexcept {});
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(traced, 0));
    return count;
}

// A stop of the host can leave a long run of zeros behind a damage.  The open reads each
// of them one time to find their start, and it searches no frame in them.
void test_the_open_reads_zeros_one_time(fs::TemporaryDirectory const& scratch) {
    constexpr std::size_t kZeros = std::size_t{1} << 20;
    StoreBytes damaged = make_damaged_store(scratch, "zeros", "zeros", record_at(4) + 4, std::byte{'7'});
    damaged.set(record_at(5) + 4, std::byte{'7'});
    put_bytes(open_directory(scratch, "zeros"), "log", damaged.view());
    const std::uint64_t with_none = bytes_of_refused_open(scratch, "zeros");
    StoreBytes longer =
        fixy::mint_heap_array(kTest.cap().alloc, fixy::HeapCount<std::byte>::constant<kZeros>(), std::byte{0});
    std::size_t place = 0;
    for (const std::byte byte : damaged) {
        longer.set(place, byte);
        ++place;
    }
    put_bytes(open_directory(scratch, "zeros"), "log", longer.view());
    const std::uint64_t with_zeros = bytes_of_refused_open(scratch, "zeros");
    CRUCIBLE_TEST_ASSERT(kTest, with_none > damaged.size() && with_zeros >= kZeros);
    CRUCIBLE_TEST_ASSERT(kTest, with_zeros < with_none + kZeros + kZeros / 8);
    const Cipher opened = open_past(scratch, "zeros", damage_of(scratch, "zeros")).expect("the door passes");
    CRUCIBLE_TEST_ASSERT(kTest, opened.log_loss().zero_bytes.raw() == kZeros - damaged.size());
    CRUCIBLE_TEST_ASSERT(kTest, opened.log_loss().lost_behind_last == 2
                                    && opened.log_loss().damaged_bytes.raw() == 2 * kSmallRecord);
}

// A process that does not take the lock writes a commit between the last look and the
// exchange.  The door sees it at the file that came out, and it does not open the
// store.  The damaged log with the commit stays at the second name, the new log stays
// at the name of the log, and the report says to read the second file first.
void test_a_write_in_the_exchange(fs::TemporaryDirectory const& scratch) {
    const StoreBytes damaged = make_damaged_store(scratch, "in", "in", record_at(2) + 4, std::byte{'7'});
    const fs::DirectoryHandle dir = open_directory(scratch, "in");
    DoorCalls calls{};
    const auto traced = trace_door(scratch, "in", damage_of(scratch, "in"), calls, [&dir](DoorCall call, std::size_t) {
        if (call == DoorCall::exchange_names) append_with_no_lock(dir);
        return Visit::proceed;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(traced, code_of(Cipher::OpenError::log_changed_in_exchange)));
    CRUCIBLE_TEST_ASSERT(kTest, traced.is_ok_and([](fp::ChildReport const& report) noexcept {
        return fixy::find(report.output(), "Read log.damaged-0000000000000034-00 before you open").is_some();
    }));
    CRUCIBLE_TEST_ASSERT(kTest, holds_one_more_record(read_bytes(dir, kFirstName), damaged));
    CRUCIBLE_TEST_ASSERT(kTest, read_bytes(dir, "log").size() == record_at(5) && !has_entry(dir, kSecondName));
}

// Two calls of the door at one time.  The second one gives store_in_use and changes
// nothing, and the first one passes.
void test_two_calls_of_the_door(fs::TemporaryDirectory const& scratch) {
    const StoreBytes damaged = make_damaged_store(scratch, "two", "two", record_at(2) + 4, std::byte{'7'});
    const crucible::cipher::DamagedLog damage = damage_of(scratch, "two");
    DoorCalls calls{};
    std::size_t refusals = 0;
    const auto traced = trace_door(scratch, "two", damage, calls, [&](DoorCall call, std::size_t) {
        // The first looks come before the lock.
        if (call == DoorCall::look_at_entry) return Visit::proceed;
        const bool is_refused = open_past(scratch, "two", damage).is_err_and([](Cipher::OpenRefusal const& refusal) {
            return refusal.reason() == Cipher::OpenError::store_in_use;
        });
        if (is_refused) ++refusals;
        return Visit::proceed;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_ended_with(traced, 0) && refusals >= calls.size()
                                    && "each call beside the door finds the store in use");
    const fs::DirectoryHandle dir = open_directory(scratch, "two");
    CRUCIBLE_TEST_ASSERT(kTest, holds_bytes(dir, kFirstName, damaged) && !has_entry(dir, kSecondName));
    CRUCIBLE_TEST_ASSERT(kTest, open_store(scratch, "two").head() == hash_of(5));
}

using PathBuffer = foundation::os::PathText<fixy::kPathBytes>;

// The log of the trace is large, so it is not on the stack of main.
TraceLog g_trace_log{};

[[nodiscard]] crucible::CipherOpenResult open_cipher(fixy::TextView root) {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    return crucible::test::open_cipher_at(ctx, ctx.cap().alloc, root);
}

// Opens a new store at root, stores one region, and persists one batch of
// session events.  True when the store gives the two hashes.
[[nodiscard]] bool store_into(PathBuffer const& root) {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    crucible::CipherOpenResult opened = open_cipher(root.c_text().view());
    if (opened.is_err()) return false;
    crucible::Cipher cipher = std::move(opened).expect("the test above found the store");
    const auto view = cipher.mint_open_view(ctx);
    fixy::BumpArena<crucible::DagArena> arena =
        fixy::mint_bump_arena<crucible::DagArena>(fixy::Quantity<fixy::unit::Byte, std::size_t>{std::size_t{1} << 16});
    const crucible::DagRef<crucible::RegionNode> region =
        foundation::core::with_arena_frame(arena, [alloc = ctx.cap().alloc](auto& frame) noexcept {
            auto ops_run = crucible::make_op_run(alloc, frame, 1);
            // A plain View of an arena run: the View carries no brand of its arena.
            const fixy::View<crucible::TraceEntry> ops = ops_run.view();
            ops.get(0).expect("the region holds one op")->schema_hash = crucible::SchemaHash{0x5EC0};
            return crucible::make_region(alloc, frame, ops_run).weaken();
        });
    const crucible::ContentHash stored = cipher.store(ctx, view, crucible::Cipher::content_addressed(region));
    fixy::session::PersistedSessionEventLog log{cipher_session_log::kSession};
    cipher_session_log::record_ticks(ctx, ctx.cap().alloc, log, 1);
    const crucible::Cipher::PersistResult persisted = cipher.persist_session_events(ctx, view, ctx.cap().alloc, log);
    return static_cast<bool>(stored) && persisted.is_ok();
}

}  // namespace

int main() {
    fixy::TestRunnerCtx const test{foundation::effects::testing::test()};
    fixy::Result<fixy::fs::TemporaryDirectory, foundation::os::Errno> made =
        crucible::test::make_scratch_directory(test);
    if (made.is_err()) {
        fixy::report(fixy::Sink::Err, "[skipped] cannot make a scratch directory under /tmp\n");
        return 0;
    }
    fixy::fs::TemporaryDirectory const scratch = std::move(made).expect("the scratch directory is made");
    PathBuffer root{};
    root.append(scratch.path().c_text()).expect("the root fits its buffer");
    root.append(fixy::TextView{"/store"}).expect("the root fits its buffer");

    auto body = [&root]() { return store_into(root); };
    const int traced = trace_child(test, body, g_trace_log);
    if (traced == kTraceRefused) {
        fixy::report(fixy::Sink::Err, "[skipped] the host does not let the test trace a child\n");
        return 0;
    }
    if (traced != 0 || g_trace_log.is_full) {
        fixy::report(fixy::Sink::Err, "the traced store failed, or its trace did not fit the log\n");
        return 1;
    }
    // The open makes the root and objects, the store makes the directory of
    // the object and renames the object, and the persist makes two
    // directories and renames the batch.
    if (change_count(g_trace_log) < 7) {
        fixy::report(fixy::Sink::Err, "the trace holds {} changes of a directory, and the store makes at least 7\n",
                     change_count(g_trace_log));
        print_trace(g_trace_log);
        return 1;
    }
    const int unsynced = first_unsynced_change(g_trace_log);
    if (unsynced >= 0) {
        fixy::report(fixy::Sink::Err, "a change of a directory has no later sync of that directory:\n");
        print_trace(g_trace_log);
        return 1;
    }
    test_the_order_of_the_door(scratch);
    test_a_stop_before_each_call(scratch);
    test_a_write_before_the_exchange(scratch);
    test_another_log_before_the_exchange(scratch);
    test_a_write_in_the_exchange(scratch);
    test_no_log_before_the_exchange(scratch);
    test_a_removal_that_fails(scratch);
    test_a_failed_look_after_the_exchange(scratch);
    test_a_change_of_the_rights(scratch);
    test_the_open_reads_zeros_one_time(scratch);
    test_two_calls_of_the_door(scratch);
    return 0;
}
