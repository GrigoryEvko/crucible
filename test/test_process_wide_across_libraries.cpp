// Each process-wide object of the runtime, written in one shared library and
// read in another.
//
// crucible_native.py loads libcrucible_vessel.so and libcrucible_dispatch.so
// with ctypes, which calls dlopen with RTLD_LOCAL, and neither library names
// the other.  The project compiles with -fvisibility=hidden.  An object that
// the two libraries both define, as every inline variable and every static of
// an inline function is defined, then has one copy in each library, and a
// write in one library is not seen in the other.  This test loads two real
// libraries in the same way, through the loader door of fixy/os/Loader.h, and
// checks that each process-wide object has one address, that each object for
// a thread is one object for that thread, that each write reaches the other
// library, and that a heap block of one library ends in the other.  Two
// objects with no marker are the control: each has a copy in each library.
// The program links the same archives as the two libraries, so it is a third
// party of each case: it shares each marked object with the libraries that it
// loads, and a heap block crosses between it and a library.  The first case
// shows that a library reads the auxiliary vector of the process and keeps its
// vDSO clock, and the second one that the report of the fallback rows of the
// kernel floor is one for each process.  The last case is the run-time witness
// of the rule static-tls.

#include "filtered_call.h"
#include "process_wide_libraries.h"

#include <crucible/CKernel.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <fixy/os/Loader.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/ChildProcess.h>
#include <foundation/os/Fork.h>
#include <foundation/os/KernelFallbacks.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/PrctlWords.h>
#include <foundation/os/Vdso.h>
#include <foundation/reflect/EnumName.h>

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

namespace fo = ::fixy::os;
namespace pwl = process_wide_libraries;

// The report of a load that the loader refused.
void report_refused_load(::fixy::CText path, fo::LoaderDiagnostic const& diagnostic) noexcept {
    ::fixy::report(::fixy::Sink::Err, "dlopen of {} failed: {}\n", path.view(), diagnostic.text());
}

// Calls body with the writer and the reader, which loads in the scope of the
// writer, and closes the reader after the body.  A refused load ends the
// process.
template <class WriterBrand, class Body>
void with_reader(fo::Library<WriterBrand> const& writer, Body& body) noexcept {
    fo::LoaderDiagnostic diagnostic{};
    fo::with_library(kTest, PROCESS_WIDE_READER_PATH, ::fixy::to(diagnostic),
                     [&body, &writer](auto const& reader) noexcept { body(writer, reader); })
        .match([](::fixy::Unit) noexcept {},
               [&diagnostic](fo::LoaderFailure) noexcept {
                   report_refused_load(PROCESS_WIDE_READER_PATH, diagnostic);
                   ::fixy::fatal("the test loads each library that it needs");
               });
}

// Calls body with the writer and the reader, each loaded as the vessel loads
// its libraries, and closes the two after the body.  The two loads are two
// call sites of the door, so the two libraries carry two brands.  A refused
// load ends the process.
template <class Body>
void with_libraries(Body& body) noexcept {
    fo::LoaderDiagnostic diagnostic{};
    fo::with_library(kTest, PROCESS_WIDE_WRITER_PATH, ::fixy::to(diagnostic),
                     [&body](auto const& writer) noexcept { with_reader(writer, body); })
        .match([](::fixy::Unit) noexcept {},
               [&diagnostic](fo::LoaderFailure) noexcept {
                   report_refused_load(PROCESS_WIDE_WRITER_PATH, diagnostic);
                   ::fixy::fatal("the test loads each library that it needs");
               });
}

// The function name of the library, of the signature of its declaration in
// process_wide_libraries.h.  The function carries the brand of the library.
template <class Signature, class Brand>
[[nodiscard]] fo::LibraryFunction<Signature, Brand> find(fo::Library<Brand> const& library, ::fixy::CText name) {
    fo::LoaderDiagnostic diagnostic{};
    return fo::find_function<Signature>(kTest, library, name, ::fixy::to(diagnostic))
        .match([](fo::LibraryFunction<Signature, Brand> function) { return function; },
               [&diagnostic, name](fo::LoaderFailure) -> fo::LibraryFunction<Signature, Brand> {
                   ::fixy::report(::fixy::Sink::Err, "dlsym of {} failed: {}\n", name.view(), diagnostic.text());
                   ::fixy::fatal("the test finds each entry point of its libraries");
               });
}

// The assert of this tree ends the process with no message, so the claim is
// written first.
[[noreturn]] void fail_claim(::fixy::TextView claim) {
    ::fixy::report(::fixy::Sink::Err, "  FAILED: {}\n", claim);
    ::fixy::fatal("a claim of test_process_wide_across_libraries failed");
}

// The value of body, which runs on a second thread that the call joins.
template <class Body>
[[nodiscard]] auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                            .expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// The report of a child that loads the writer and the reader, as the vessel
// loads its two libraries, and then gives the two to body.  The child makes
// the loads itself, so its standard error also holds each write of a load.
template <class Body>
[[nodiscard]] ::fixy::process::ChildReport run_with_libraries(::fixy::TestRunnerCtx const& test, Body body) {
    ::fixy::process::Child child = ::fixy::process::spawn_child(test, [&body] noexcept {
                                       with_libraries(body);
                                   }).expect("the test starts a child");
    return ::fixy::process::wait(std::move(child)).expect("the test waits for its child");
}

template <class Brand>
void report_floor_fallbacks_in(fo::Library<Brand> const& library) noexcept {
    find<decltype(process_wide_report_floor_fallbacks)>(library, "process_wide_report_floor_fallbacks")();
}

template <class Brand>
void open_init_door_in(fo::Library<Brand> const& library) noexcept {
    find<decltype(process_wide_open_init_door)>(library, "process_wide_open_init_door")();
}

// The report of the fallback rows of the kernel floor, and of the functions that
// the vDSO does not give, is one for each process, and the load of a library
// writes none of it.  A process spends the cell of the report one time, so each
// part runs in a child of its own, and the child loads the two libraries after
// the fork.  The release of the floor lacks each fallback row above it, so its
// text is the witness of a report.  The release of this host can lack no row, and
// its text is then empty when the vDSO gives each function.
void test_one_fallback_report_for_the_process(::fixy::TestRunnerCtx const& test) {
    namespace os = ::foundation::os;
    ::fixy::FixedText<os::kernel_fallback_text_capacity> floor_text{};
    static_cast<void>(os::format_start_report(os::minimum_kernel(), floor_text).expect("the report of the floor fits"));
    if (floor_text.size() == 0) fail_claim("the release of the floor lacks a fallback row");
    ::fixy::FixedText<os::kernel_fallback_text_capacity> running_text{};
    static_cast<void>(
        os::format_start_report(os::running_kernel(), running_text).expect("the report of this host fits"));

    ::fixy::process::ChildReport const loaded = run_with_libraries(test, [](auto const&, auto const&) noexcept {});
    if (!(loaded.is_exit_with(0) && loaded.output().size() == 0)) {
        fail_claim("the load of the two libraries writes nothing before the init door");
    }

    ::fixy::process::ChildReport const two_units =
        run_with_libraries(test, [](auto const& writer, auto const& reader) noexcept {
            report_floor_fallbacks_in(writer);
            report_floor_fallbacks_in(reader);
            open_init_door_in(reader);
            open_init_door_in(writer);
        });
    if (!(two_units.is_exit_with(0) && two_units.output() == floor_text.view())) {
        fail_claim("of four reports in two libraries, only the first writes");
    }

    ::fixy::process::ChildReport const door_first =
        run_with_libraries(test, [](auto const& writer, auto const& reader) noexcept {
            open_init_door_in(writer);
            report_floor_fallbacks_in(reader);
            open_init_door_in(reader);
        });
    if (!(door_first.is_exit_with(0) && door_first.output() == running_text.view())) {
        fail_claim(
            "the init door of one library writes the report of the running kernel and spends the report of the other");
    }
    ::fixy::check::pass(test, "  test_one_fallback_report_for_the_process: PASSED\n");
}

// The code of a child whose host refuses a filter of system calls.
constexpr std::uint8_t kNoFilter = 4;

// A kernel before 6.4.7, which has no PR_GET_AUXV.
constexpr ::crucible::test::FilteredCall kNoAuxiliaryCall{.call = ::crucible::test::FilteredSyscall::prctl,
                                                          .argument = ::crucible::test::CallArgument::first,
                                                          .value = ::foundation::os::kPrctlGetAuxiliaryVector,
                                                          .error = ::fixy::some(::foundation::os::Errno::einval)};

// Whether the process reads the clock through the vDSO.
[[nodiscard]] bool has_vdso_clock() noexcept {
    constexpr std::int32_t kClockMonotonic = 1;
    return ::foundation::os::read_vdso_clock(kClockMonotonic).is_some();
}

// Whether the library kept the auxiliary vector that the program kept: the page
// size, the smallest signal stack, and each other entry of the door.
template <class Brand>
[[nodiscard]] bool keeps_the_vector(fo::Library<Brand> const& library) noexcept {
    namespace os = ::foundation::os;
    auto const read = find<decltype(process_wide_read_auxiliary)>(library, "process_wide_read_auxiliary");
    bool is_same = read(os::AuxiliaryEntry::page_size) != 0;
    ::foundation::reflect::for_each_enumerator_value<os::AuxiliaryEntry>([&](os::AuxiliaryEntry entry) noexcept {
        is_same = is_same && read(entry) == os::read_auxiliary(entry).value_or(0);
    });
    return is_same;
}

// Writes what a process has after it loads the two libraries: whether each
// library kept the auxiliary vector, and whether the process has a vDSO clock.
void report_start_facts() noexcept {
    auto write_facts = [](auto const& writer, auto const& reader) noexcept {
        bool const has_vector = keeps_the_vector(writer) && keeps_the_vector(reader);
        ::fixy::report(::fixy::Sink::Err, "vector {}, clock {}", has_vector, has_vdso_clock());
    };
    with_libraries(write_facts);
}

// Whether the process ended with 0 after the facts: the vector as stated, and a
// clock exactly when this program has one.
[[nodiscard]] bool has_start_facts(::fixy::process::ChildReport const& report, bool has_vector) noexcept {
    ::fixy::FixedText<64> expected{};
    static_cast<void>(
        ::fixy::format(expected, "vector {}, clock {}", has_vector, has_vdso_clock()).expect("the facts fit the text"));
    return report.is_exit_with(0) && report.output() == expected.view();
}

// Whether a child of the process door makes itself dumpable, and whether a
// filter refuses its PR_GET_AUXV.
enum class ChildDump : std::uint8_t {
    refused,
    permitted,
};
enum class AuxiliaryCall : std::uint8_t {
    filtered,
    given,
};

// The report of a child that writes its start facts.  A child whose host refuses
// the filter ends with kNoFilter.
[[nodiscard]] ::fixy::process::ChildReport run_start_facts(::fixy::TestRunnerCtx const& test, ChildDump dump,
                                                           AuxiliaryCall call) {
    ::fixy::process::Child child =
        ::fixy::process::spawn_child(test, [test, dump, call] noexcept {
            if (dump == ChildDump::permitted) ::foundation::os::detail::make_child_dumpable_();
            if (call == AuxiliaryCall::filtered && !::crucible::test::filter_call(kNoAuxiliaryCall)) {
                ::fixy::process::exit_now(test, kNoFilter);
            }
            report_start_facts();
        }).expect("the test starts a child");
    return ::fixy::process::wait(std::move(child)).expect("the test waits for its child");
}

// A library that opens in a process reads the auxiliary vector of the process,
// and the process keeps its vDSO clock.  Three children load the two libraries:
//   - A child of the process door is not dumpable, so only root reads its
//     /proc/self/auxv.  PR_GET_AUXV gives each library the vector.
//   - A dumpable child whose filter refuses PR_GET_AUXV.  Each library reads the
//     same vector from the file.
//   - A child that is not dumpable, with the filter.  The libraries get no
//     vector, so their start-up hooks find no vDSO.  The program found the clock
//     before the fork, and a miss does not replace it.
// A kernel with no PR_GET_AUXV prints one skip line, and so does a host that
// refuses a filter, such as qemu-user, and a test that root runs.
void test_a_library_reads_the_start_facts(::fixy::TestRunnerCtx const& test) {
    namespace os = ::foundation::os;
    if (os::judge_flag(os::KernelFlag::auxiliary_vector_call, os::running_kernel()) == os::FlagVerdict::admitted) {
        if (!has_start_facts(run_start_facts(test, ChildDump::refused, AuxiliaryCall::given), true)) {
            fail_claim("a library reads the auxiliary vector of a process that is not dumpable");
        }
    } else {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the kernel has no PR_GET_AUXV\n");
    }

    ::fixy::process::ChildReport const from_file = run_start_facts(test, ChildDump::permitted, AuxiliaryCall::filtered);
    if (from_file.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the host refuses a filter of the system calls of a process\n");
        return;
    }
    if (!has_start_facts(from_file, true)) {
        fail_claim("a library reads the auxiliary vector from the file when the kernel refuses the call");
    }

    ::fixy::process::ChildReport const refused = run_start_facts(test, ChildDump::refused, AuxiliaryCall::filtered);
    if (has_start_facts(refused, true)) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] this user reads the files of a process that is not dumpable\n");
    } else if (!has_start_facts(refused, false)) {
        fail_claim("a library that gets no auxiliary vector keeps the vDSO clock of the process");
    }
    ::fixy::check::pass(test, "  test_a_library_reads_the_start_facts: PASSED\n");
}

template <class WriterBrand, class ReaderBrand>
void test_each_object_has_one_address(fo::Library<WriterBrand> const& writer, fo::Library<ReaderBrand> const& reader) {
    auto const writer_key = find<decltype(process_wide_object_key)>(writer, "process_wide_object_key");
    auto const reader_key = find<decltype(process_wide_object_key)>(reader, "process_wide_object_key");
    unsigned index = 0;
    while (writer_key(index).is_some()) {
        bool const is_one_in_libraries = writer_key(index) == reader_key(index);
        if (!is_one_in_libraries) {
            ::fixy::report(::fixy::Sink::Err, "  object {}: the writer and the reader see two addresses\n", index);
        }
        CRUCIBLE_TEST_ASSERT(kTest, is_one_in_libraries);
        bool const is_one_in_program = pwl::own_object_key(index) == writer_key(index);
        if (!is_one_in_program) {
            ::fixy::report(::fixy::Sink::Err, "  object {}: the program and the writer see two addresses\n", index);
        }
        CRUCIBLE_TEST_ASSERT(kTest, is_one_in_program);
        ++index;
    }
    CRUCIBLE_TEST_ASSERT(kTest, reader_key(index).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, index > 0);

    auto const writer_control = find<decltype(process_wide_control_key)>(writer, "process_wide_control_key");
    auto const reader_control = find<decltype(process_wide_control_key)>(reader, "process_wide_control_key");
    for (unsigned control = 0; writer_control(control).is_some(); ++control) {
        if (writer_control(control) == reader_control(control)) {
            fail_claim("an object with no marker has a copy in each library, so the two libraries are loaded apart");
        }
        if (pwl::own_control_key(control) == writer_control(control)) {
            fail_claim("an object with no marker has a copy in the program, so the program shares only marked objects");
        }
    }
    ::fixy::check::pass(kTest, "  test_each_object_has_one_address: PASSED ({} objects)\n", index);
}

// A marked thread_local object is one object for each thread, whatever
// library reads it: the two libraries see one address on one thread, a write
// in the writer is read in the reader on that thread, and a second thread has
// an object of its own.
template <class WriterBrand, class ReaderBrand>
void test_each_thread_object_is_one_for_the_thread(fo::Library<WriterBrand> const& writer,
                                                   fo::Library<ReaderBrand> const& reader) {
    auto const writer_key = find<decltype(process_wide_thread_object_key)>(writer, "process_wide_thread_object_key");
    auto const reader_key = find<decltype(process_wide_thread_object_key)>(reader, "process_wide_thread_object_key");
    auto const writer_set = find<decltype(process_wide_set_thread_objects)>(writer, "process_wide_set_thread_objects");
    auto const reader_value =
        find<decltype(process_wide_thread_object_value)>(reader, "process_wide_thread_object_value");

    writer_set(7);
    unsigned count = 0;
    while (writer_key(count).is_some()) {
        if (!(writer_key(count) == reader_key(count))) {
            fail_claim("the two libraries see one address for a thread object on the main thread");
        }
        if (!(pwl::own_thread_object_key(count) == writer_key(count))) {
            fail_claim("the program and the libraries see one address for a thread object on the main thread");
        }
        ++count;
    }
    if (count != 3) fail_claim("three thread objects are listed");
    if (pwl::own_thread_object_value(3) != 7) {
        fail_claim("the program reads the ThreadLocalRef cell that the writer library wrote on this thread");
    }
    if (!(reader_value(0) == 7 && reader_value(1) == 7 && reader_value(2) == 1)) {
        fail_claim("the reader reads the values that the writer wrote on the main thread");
    }
    if (reader_value(3) != 7) {
        fail_claim("the reader library reads the ThreadLocalRef cell that the writer library wrote on this thread");
    }

    pwl::ObjectKey const main_key = writer_key(0);
    bool const is_other_thread_right = on_other_thread([writer_key, reader_key, writer_set, reader_value, count,
                                                        main_key] noexcept {
        bool is_right = !(writer_key(0) == main_key);
        for (unsigned index = 0; index < count; ++index) {
            is_right = is_right && writer_key(index) == reader_key(index);
            is_right = is_right && pwl::own_thread_object_key(index) == writer_key(index);
            is_right = is_right && reader_value(index) == 0;
        }
        is_right = is_right && reader_value(3) == 0;
        writer_set(9);
        return is_right && reader_value(0) == 9 && reader_value(1) == 9 && reader_value(2) == 1 && reader_value(3) == 9;
    });
    if (!is_other_thread_right) {
        fail_claim("a second thread has objects of its own, one address in the two libraries, and sees its own writes");
    }
    if (!(reader_value(0) == 7 && reader_value(1) == 7)) {
        fail_claim("the write of the second thread did not reach the main thread");
    }
    ::fixy::check::pass(kTest, "  test_each_thread_object_is_one_for_the_thread: PASSED ({} objects)\n", count);
}

// The cell of the heap of a thread and the root of the allocator of the base
// (foundation/alloc/Root.h).  The cell is one object for each thread, whatever
// party reads it: the program and the two libraries see one cell and one heap
// on the main thread.  A new thread has a cell of its own, whose start value is
// the sentinel in each party.  After the init of the root in the writer, the
// reader sees the map of the host window in the sentinel.  After a claim in the
// writer, the reader and the program see the same heap id on that thread.
template <class WriterBrand, class ReaderBrand>
void test_one_heap_cell_for_the_thread(fo::Library<WriterBrand> const& writer, fo::Library<ReaderBrand> const& reader) {
    auto const writer_cell = find<decltype(process_wide_heap_cell_key)>(writer, "process_wide_heap_cell_key");
    auto const reader_cell = find<decltype(process_wide_heap_cell_key)>(reader, "process_wide_heap_cell_key");
    auto const writer_sentinel = find<decltype(process_wide_heap_is_sentinel)>(writer, "process_wide_heap_is_sentinel");
    auto const reader_sentinel = find<decltype(process_wide_heap_is_sentinel)>(reader, "process_wide_heap_is_sentinel");
    ::fixy::AddressKey const main_cell = pwl::own_heap_cell_key();
    if (!(writer_cell() == main_cell && reader_cell() == main_cell)) {
        fail_claim("the program and the two libraries see one heap cell on the main thread");
    }
    int const is_main_sentinel = pwl::is_own_heap_sentinel() ? 1 : 0;
    if (!(writer_sentinel() == is_main_sentinel && reader_sentinel() == is_main_sentinel)) {
        fail_claim("the program and the two libraries read one heap in the cell of the main thread");
    }
    bool const is_other_thread_right =
        on_other_thread([writer_cell, reader_cell, writer_sentinel, reader_sentinel, main_cell] noexcept {
            ::fixy::AddressKey const own_cell = pwl::own_heap_cell_key();
            bool const is_one_cell = writer_cell() == own_cell && reader_cell() == own_cell && !(own_cell == main_cell);
            return is_one_cell && pwl::is_own_heap_sentinel() && writer_sentinel() == 1 && reader_sentinel() == 1;
        });
    if (!is_other_thread_right) {
        fail_claim("a new thread has a heap cell of its own, one in each party, that names the sentinel");
    }

    find<decltype(process_wide_start_alloc_root)>(writer, "process_wide_start_alloc_root")();
    auto const reader_map =
        find<decltype(process_wide_sentinel_holds_host_map)>(reader, "process_wide_sentinel_holds_host_map");
    if (reader_map() != 1) fail_claim("the reader sees the map of the host window in the sentinel after the init");

    find<decltype(process_wide_claim_heap)>(writer, "process_wide_claim_heap")();
    auto const writer_id = find<decltype(process_wide_heap_id)>(writer, "process_wide_heap_id");
    auto const reader_id = find<decltype(process_wide_heap_id)>(reader, "process_wide_heap_id");
    if (!(writer_id() != 0 && writer_id() == reader_id() && reader_sentinel() == 0)) {
        fail_claim("after a claim in the writer, the reader sees the same heap id on the thread");
    }
    if (pwl::own_heap_id() != writer_id()) {
        fail_claim("after a claim in the writer, the program sees the same heap id on the thread");
    }
    ::fixy::check::pass(kTest, "  test_one_heap_cell_for_the_thread: PASSED (heap id {})\n", reader_id());
}

// The table of the thread slots and the fork epoch are one for the process:
// a thread has one slot whatever library claims it, and the two libraries
// read one epoch.
template <class WriterBrand, class ReaderBrand>
void test_one_slot_for_the_thread(fo::Library<WriterBrand> const& writer, fo::Library<ReaderBrand> const& reader) {
    auto const writer_slot = find<decltype(process_wide_thread_slot)>(writer, "process_wide_thread_slot");
    auto const reader_slot = find<decltype(process_wide_thread_slot)>(reader, "process_wide_thread_slot");
    if (writer_slot() != reader_slot()) fail_claim("the two libraries see one slot of the main thread");
    std::uint32_t const main_slot = reader_slot();
    // The reader claims the slot of the new thread, and the writer reads it.
    bool const is_other_thread_right = on_other_thread([writer_slot, reader_slot, main_slot] noexcept {
        std::uint32_t const claimed = reader_slot();
        return claimed != main_slot && writer_slot() == claimed;
    });
    if (!is_other_thread_right) fail_claim("a new thread has a slot of its own, one in the two libraries");
    auto const writer_epoch = find<decltype(process_wide_fork_epoch)>(writer, "process_wide_fork_epoch");
    auto const reader_epoch = find<decltype(process_wide_fork_epoch)>(reader, "process_wide_fork_epoch");
    if (writer_epoch() != reader_epoch()) fail_claim("the two libraries read one fork epoch");
    ::fixy::check::pass(kTest, "  test_one_slot_for_the_thread: PASSED (slot {})\n", main_slot);
}

// The blocks that one party mints end in another one, in each direction, for
// the boxes in their slots and for a span.  The parties are the program and the
// two libraries.  Each one links the archive of the base, so each one holds its
// own code of the allocation door, and the allocator behind the three is one.
// The slabs of a second allocator would refuse the boxes at their release.
template <class WriterBrand, class ReaderBrand>
void test_a_block_crosses_the_libraries(fo::Library<WriterBrand> const& writer,
                                        fo::Library<ReaderBrand> const& reader) {
    auto const writer_mint = find<decltype(process_wide_mint_blocks)>(writer, "process_wide_mint_blocks");
    auto const reader_mint = find<decltype(process_wide_mint_blocks)>(reader, "process_wide_mint_blocks");
    auto const writer_end = find<decltype(process_wide_end_blocks)>(writer, "process_wide_end_blocks");
    auto const reader_end = find<decltype(process_wide_end_blocks)>(reader, "process_wide_end_blocks");
    pwl::CrossingBlocks blocks{};
    for (std::uint64_t round = 1; round <= 3; ++round) {
        writer_mint(blocks, round);
        if (!reader_end(blocks, round)) fail_claim("the reader ends the blocks of the writer with their values");
        reader_mint(blocks, round);
        if (!writer_end(blocks, round)) fail_claim("the writer ends the blocks of the reader with their values");
        writer_mint(blocks, round);
        if (!pwl::end_blocks(blocks, round)) fail_claim("the program ends the blocks of the writer with their values");
        pwl::mint_blocks(blocks, round);
        if (!reader_end(blocks, round)) fail_claim("the reader ends the blocks of the program with their values");
    }
    // The blocks of the program end in the reader on another thread, and the
    // blocks that the reader mints there end in the program.
    pwl::mint_blocks(blocks, 7);
    bool const is_other_thread_right = on_other_thread([reader_mint, reader_end, &blocks] noexcept {
        bool const is_right = reader_end(blocks, 7);
        reader_mint(blocks, 8);
        return is_right;
    });
    if (!(is_other_thread_right && pwl::end_blocks(blocks, 8))) {
        fail_claim("the blocks cross between the program and the reader, and between two threads");
    }
    ::fixy::check::pass(kTest, "  test_a_block_crosses_the_libraries: PASSED\n");
}

// The count that the entry process_wide_count_calls of the writer gives in a
// scope of its own, which closes the library at its end.
[[nodiscard]] std::uint64_t count_calls_in_a_scope() noexcept {
    fo::LoaderDiagnostic diagnostic{};
    return fo::with_library(kTest, PROCESS_WIDE_WRITER_PATH, ::fixy::to(diagnostic),
                            [](auto const& writer) noexcept {
                                return find<decltype(process_wide_count_calls)>(writer, "process_wide_count_calls")();
                            })
        .expect("the test loads the writer");
}

// A library that links the base stays loaded after its last close, so the
// second load finds its state.  The process-wide objects of the program hold
// addresses of the code of the library, such as its fork hooks, and an unload
// would leave them there.
void test_a_closed_library_stays_loaded() {
    std::uint64_t const first = count_calls_in_a_scope();
    std::uint64_t const second = count_calls_in_a_scope();
    if (!(first == 1 && second == 2)) fail_claim("a library that links the base stays loaded after its last close");
    ::fixy::check::pass(kTest, "  test_a_closed_library_stays_loaded: PASSED\n");
}

template <class WriterBrand, class ReaderBrand>
void test_the_reader_sees_each_write(fo::Library<WriterBrand> const& writer, fo::Library<ReaderBrand> const& reader) {
    find<decltype(process_wide_write)>(writer, "process_wide_write")();
    auto const classify = find<decltype(process_wide_classify)>(reader, "process_wide_classify");
    auto const schema_name = find<decltype(process_wide_schema_name)>(reader, "process_wide_schema_name");

    if (classify(pwl::kPublishedHash) != std::to_underlying(crucible::CKernelId::GEMM_MM)) {
        fail_claim("the reader library sees the static kernel table that the writer published");
    }
    if (classify(pwl::kRegisteredHash) != std::to_underlying(crucible::CKernelId::EWISE_ADD)) {
        fail_claim("the reader library sees the kernel that the writer registered");
    }
    if (!(schema_name(pwl::kNamedHash) == ::fixy::TextView{pwl::kSchemaName})) {
        fail_claim("the reader library sees the schema name that the writer registered");
    }
    ::fixy::check::pass(kTest, "  test_the_reader_sees_each_write: PASSED\n");
}

// The second claim ends the process, so it runs on a second thread of a
// child through expect_dies of the Check family.  The test process has one
// thread at the fork, so the child may start the second thread.
template <class WriterBrand, class ReaderBrand>
void test_the_reader_sees_the_claim(::fixy::TestRunnerCtx const& test, fo::Library<WriterBrand> const& writer,
                                    fo::Library<ReaderBrand> const& reader) {
    auto const is_usable = find<decltype(process_wide_is_brand_usable)>(reader, "process_wide_is_brand_usable");
    auto const claim_a_second_brand =
        find<decltype(process_wide_claim_a_second_brand)>(reader, "process_wide_claim_a_second_brand");

    void* const brand = find<decltype(process_wide_claim_brand)>(writer, "process_wide_claim_brand")();
    if (is_usable() != 1) fail_claim("the thread that holds the claim can use the brand");
    if (on_other_thread(is_usable) != 0) {
        fail_claim("the reader library refuses a thread that holds no claim, because it sees the writer's claim");
    }
    ::fixy::check::expect_dies(
        test,
        [claim_a_second_brand] noexcept {
            ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
            auto body = claim_a_second_brand;
            static_cast<void>(::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body)));
        },
        ::fixy::TextView{"foundation: fatal invariant failed: outcome != ClaimOutcome::brand_held_by_other_thread"});

    find<decltype(process_wide_release_brand)>(writer, "process_wide_release_brand")(brand);
    if (on_other_thread(is_usable) != 1) fail_claim("the claim ends when its brand is destroyed");
    ::fixy::check::pass(test, "  test_the_reader_sees_the_claim: PASSED\n");
}

// True when dlopen loads the plant of the rule static-tls.  The end of the
// scope of a load that succeeds closes the plant.
[[nodiscard]] bool does_plant_load() noexcept {
    fo::LoaderDiagnostic diagnostic{};
    bool const is_loaded =
        fo::with_library(kTest, STATIC_TLS_PLANT_PATH, ::fixy::to(diagnostic), [](auto const&) noexcept {}).is_ok();
    if (!is_loaded) report_refused_load(STATIC_TLS_PLANT_PATH, diagnostic);
    return is_loaded;
}

// The run-time witness of the rule static-tls.  The control and the plant come
// from one source file, and only the size of their initial-exec block is
// different.  The block of the control holds the limit of the rule,
// and it loads after the writer and the reader.  The block of the plant is
// larger than the static TLS that glibc keeps free, and dlopen refuses it.  The
// two sizes are the only difference, so the test does not read the text of
// dlerror.  This case runs last, after the writer and the reader are loaded.
// The plant loads in the scope of the control, so the control stays loaded.
void test_static_tls_holds_the_rule_threshold() {
    fo::LoaderDiagnostic diagnostic{};
    bool const is_control_loaded =
        fo::with_library(kTest, STATIC_TLS_CONTROL_PATH, ::fixy::to(diagnostic), [](auto const&) noexcept {
            if (does_plant_load()) {
                fail_claim("dlopen refuses a library whose initial-exec block is larger than the free static TLS of "
                           "glibc");
            }
        }).is_ok();
    if (!is_control_loaded) {
        report_refused_load(STATIC_TLS_CONTROL_PATH, diagnostic);
        fail_claim("a library whose initial-exec block holds the limit of the rule static-tls loads after the "
                   "writer and the reader");
    }
    ::fixy::check::pass(kTest, "  test_static_tls_holds_the_rule_threshold: PASSED\n");
}

}  // namespace

namespace {

constexpr ::fixy::TextView kOneRow{"one free row of the fork table\n"};

// Adds hooks to the table of foundation/os/Fork.h until it is full, which ends the
// process, and writes one line for each row that was free.
[[noreturn]] void take_each_free_fork_row() noexcept {
    for (;;) {
        static_cast<void>(::foundation::os::register_fork_hooks(::foundation::os::ForkHooks{}).is_ok());
        ::fixy::report(::fixy::Sink::Err, "{}", kOneRow);
    }
}

// The count of the lines of take_each_free_fork_row in the output of a child that a
// full table ended.
[[nodiscard]] std::size_t count_free_fork_rows(::fixy::process::ChildReport const& report) noexcept {
    if (::fixy::find(report.output(), ::fixy::TextView{"register_fork_hooks finds no free row"}).is_none()) {
        fail_claim("a full table of the fork hooks ends the process");
    }
    std::size_t count = 0;
    ::fixy::TextView rest = report.output();
    for (bool is_found = true; is_found;) {
        is_found = ::fixy::find(rest, kOneRow)
                       .match(
                           [&rest, &count](std::size_t place) noexcept {
                               std::size_t const next = place + kOneRow.size();
                               rest = rest.window(next, rest.size() - next).expect("the rest is in the output");
                               ++count;
                               return true;
                           },
                           [] noexcept { return false; });
    }
    return count;
}

// A start step that adds a fork hook adds it one time for the process, however many
// libraries hold its archive.  So a process with the two libraries has as many
// free rows in its table as the program alone.  A step with no such guard ends the
// process at the load of a later library.
void test_the_libraries_take_no_fork_row(::fixy::TestRunnerCtx const& test) {
    if (!pwl::refuses_the_lock_of_no_directory()) fail_claim("a handle with no directory gives no lock");
    if (!pwl::closes_a_seal_of_its_own()) fail_claim("a seal closes with no writer");
    ::fixy::process::ChildReport const alone =
        ::fixy::process::wait(::fixy::process::spawn_child(test, &take_each_free_fork_row).expect("a child starts"))
            .expect("the test waits for its child");
    ::fixy::process::ChildReport const beside =
        run_with_libraries(test, [](auto const&, auto const&) { take_each_free_fork_row(); });
    std::size_t const free_rows = count_free_fork_rows(alone);
    if (free_rows == 0 || count_free_fork_rows(beside) != free_rows) {
        ::fixy::report(::fixy::Sink::Err, "  {} free rows alone, and {} with the two libraries\n", free_rows,
                       count_free_fork_rows(beside));
        fail_claim("the two libraries take no row of the fork table");
    }
    ::fixy::check::pass(test, "  test_the_libraries_take_no_fork_row: PASSED ({} free rows)\n", free_rows);
}

}  // namespace

// With no argument, every case runs.  One argument names the one case to run,
// so that each case can be seen to fail on its own.  The argument door of
// fixy/os/Args.h reads the argument.
int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::os::Args const arguments = ::fixy::os::args();
    const auto is_selected = [&arguments](::fixy::TextView const name) noexcept {
        return arguments.get(1).match([name](::fixy::CText const argument) noexcept { return argument.view() == name; },
                                      [] noexcept { return true; });
    };
    ::fixy::report(::fixy::Sink::Out, "test_process_wide_across_libraries:\n");
    // The children of these three cases load the two libraries themselves, so they
    // run before this process loads them.
    if (is_selected(::fixy::TextView{"start_facts"})) test_a_library_reads_the_start_facts(test);
    if (is_selected(::fixy::TextView{"fallbacks"})) test_one_fallback_report_for_the_process(test);
    if (is_selected(::fixy::TextView{"fork_rows"})) test_the_libraries_take_no_fork_row(test);
    if (is_selected(::fixy::TextView{"closes"})) test_a_closed_library_stays_loaded();
    auto run_cases = [&test, &is_selected](auto const& writer, auto const& reader) noexcept {
        if (is_selected(::fixy::TextView{"addresses"})) test_each_object_has_one_address(writer, reader);
        if (is_selected(::fixy::TextView{"threads"})) test_each_thread_object_is_one_for_the_thread(writer, reader);
        if (is_selected(::fixy::TextView{"heaps"})) test_one_heap_cell_for_the_thread(writer, reader);
        if (is_selected(::fixy::TextView{"blocks"})) test_a_block_crosses_the_libraries(writer, reader);
        if (is_selected(::fixy::TextView{"slots"})) test_one_slot_for_the_thread(writer, reader);
        if (is_selected(::fixy::TextView{"writes"})) test_the_reader_sees_each_write(writer, reader);
        if (is_selected(::fixy::TextView{"claim"})) test_the_reader_sees_the_claim(test, writer, reader);
        if (is_selected(::fixy::TextView{"static_tls"})) test_static_tls_holds_the_rule_threshold();
    };
    with_libraries(run_cases);
    ::fixy::check::pass(test, "test_process_wide_across_libraries: all tests passed\n");
    return 0;
}
