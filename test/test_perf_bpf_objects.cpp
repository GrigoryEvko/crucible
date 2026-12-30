// Each BPF object that the build embeds is an ELF object of the BPF machine.
//
// cmake/CrucibleBpf.cmake compiles each program that CMakeLists.txt names with
// crucible_bpf_program, and it embeds the object in an embed unit of
// crucible_perf.  The test calls the function of each embed unit in the walks
// of bpf_embedded_objects.h and reads the head of its bytes: the ELF magic,
// the 64-bit class, the little-endian data and the machine EM_BPF.  The test
// loads no program, so it needs no capability.  A BpfObject counts at most its
// bound of outcomes, and a settle past the bound gets false, with no end of
// the process.  The probe of a tracepoint finds the id file of an event only
// beneath a root of its set.

#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/BpfObjects.h>
#include <crucible/perf/detail/Tracepoint.h>
#include <fixy/Core.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>

#include "bpf_embedded_objects.h"

#include <cstddef>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace detail = crucible::perf::detail;

namespace {

// The head of an ELF header: e_ident (16 bytes), e_type (2 bytes) and
// e_machine (2 bytes).
inline constexpr std::size_t kElfHeadBytes = 20;

// The bytes 0 to 3 of e_ident are the magic, byte 4 is the class and byte 5
// is the data encoding.  ELFCLASS64 is 2 and ELFDATA2LSB is 1.  e_machine is
// a little-endian word at byte 18, and EM_BPF is 247.
[[nodiscard]] bool is_bpf_elf_head(::fixy::View<unsigned char const, kElfHeadBytes> head) noexcept {
    bool const has_magic = head.at(::fixy::index<0>()) == 0x7fu && head.at(::fixy::index<1>()) == 'E'
                        && head.at(::fixy::index<2>()) == 'L' && head.at(::fixy::index<3>()) == 'F';
    bool const is_elf64_lsb = head.at(::fixy::index<4>()) == 2u && head.at(::fixy::index<5>()) == 1u;
    bool const is_bpf_machine = head.at(::fixy::index<18>()) == 247u && head.at(::fixy::index<19>()) == 0u;
    return has_magic && is_elf64_lsb && is_bpf_machine;
}

// Ends the test when the bytes of the object of name are empty, or when
// they do not start with the head of an ELF object of the BPF machine.
void expect_bpf_object(::fixy::TextView name, detail::ObjectBytes bytes) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, bytes.size() > 0);
    bool const is_bpf_object = bytes.window<kElfHeadBytes>(0).match(
        [](::fixy::View<unsigned char const, kElfHeadBytes> head) noexcept { return is_bpf_elf_head(head); },
        []() noexcept { return false; });
    CRUCIBLE_TEST_ASSERT(kTest, is_bpf_object);
    ::fixy::check::pass(kTest, "  {}: {} bytes\n", name, bytes.size());
}

// Each walk of the embedded objects gives each of its objects one time.
void test_each_embedded_object() {
    std::size_t objects = 0;
    auto const visit = [&objects](::fixy::TextView name, detail::ObjectBytes bytes) noexcept {
        expect_bpf_object(name, bytes);
        ++objects;
    };
    ::crucible::test::for_each_perf_object(visit);
    CRUCIBLE_TEST_ASSERT(kTest, objects == ::crucible::test::kPerfObjects);
    ::crucible::test::for_each_stub_object(visit);
    CRUCIBLE_TEST_ASSERT(kTest, objects == ::crucible::test::kPerfObjects + ::crucible::test::kStubObjects);
    // The walk of the declarations gives the same objects, so no list lacks one.
    std::size_t declared = 0;
    ::crucible::test::for_each_embedded_object([&declared](::fixy::TextView name, detail::ObjectBytes bytes) noexcept {
        expect_bpf_object(name, bytes);
        ++declared;
    });
    CRUCIBLE_TEST_ASSERT(kTest, declared == objects);
    ::fixy::check::pass(kTest, "  test_each_embedded_object: PASSED\n");
}

// An object of two link slots counts two outcomes.  A third settle gets false
// and counts no failure, so attach_failures() stays within its bound, and the
// process goes on.  An owner with no link is an attach here, so the test needs no
// capability.
void test_settle_refuses_an_outcome_past_the_bound() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    detail::BpfObject<2> failing{};
    for (int turn = 0; turn < 3; ++turn) {
        CRUCIBLE_TEST_ASSERT(kTest, !failing.settle(alloc, ::fixy::err(::foundation::os::Errno::enoent)));
    }
    CRUCIBLE_TEST_ASSERT(kTest, failing.attached().value() == 0 && failing.attach_failures().value() == 2);

    detail::BpfObject<2> attaching{};
    for (int turn = 0; turn < 3; ++turn) {
        bool const is_kept =
            attaching.settle(alloc, detail::AttachedProgram{::fixy::os::UnsharedHandle<::fixy::bpf::LinkHandle>{}});
        CRUCIBLE_TEST_ASSERT(kTest, is_kept == (turn < 2));
    }
    CRUCIBLE_TEST_ASSERT(kTest, attaching.attached().value() == 2 && attaching.attach_failures().value() == 0);
    ::fixy::check::pass(kTest, "  test_settle_refuses_an_outcome_past_the_bound: PASSED\n");
}

using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;

// Makes the directory of an event beneath events, with an id file of text.
void put_event(::fixy::fs::TemporaryDirectory const& events, ::fixy::CText directory, ::fixy::CText id_file,
               ::fixy::TextView text) {
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::make_directory_at(kTest, events.ref(), directory).is_ok());
    ::fixy::fs::FileOf<WriteTruncate> const file =
        ::fixy::fs::mint_file_at<WriteTruncate>(kTest, events.ref(), id_file).expect("the id file opens").consume();
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::write_full(kTest, file.ref(), text).is_ok());
}

// The number of a tracepoint is the text of the id file of its event beneath
// the directory of the events, and the directory opens beneath a root of the
// set.  A scratch directory beneath the tmp root stands for the directory, so
// the test needs no tracefs and no capability.  An event with no id file, and a
// text that is no number of 32 bits, have no number.  The largest number of 32
// bits is no number of a tracepoint either.  A directory that does not
// exist beneath the sys root, and one beneath no root of the set, do not open.
void test_reads_the_number_of_a_tracepoint() {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    ::fixy::fs::TemporaryDirectory const scratch =
        std::move(::fixy::fs::mint_temporary_directory(kTest, roots.ref()).expect("the scratch directory opens"))
            .consume();
    put_event(scratch, "sched_switch", "sched_switch/id", "314\n");
    put_event(scratch, "largest", "largest/id", "4294967294\n");
    put_event(scratch, "no_id", "no_id/id", "4294967295\n");
    put_event(scratch, "empty", "empty/id", "");
    put_event(scratch, "too_large", "too_large/id", "4294967296\n");
    put_event(scratch, "too_long", "too_long/id", "000000000000000000000000000000000314\n");
    put_event(scratch, "no_number", "no_number/id", "31x\n");
    ::fixy::AbsolutePath const path =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(scratch.path().view()))
            .expect("the path of the scratch directory passes the checks of a path");
    detail::EventsDirectory const events =
        detail::open_events_directory_at(kTest, roots.ref(), path).expect("the scratch directory opens");

    using ::fixy::perf::TracepointId;
    CRUCIBLE_TEST_ASSERT(kTest,
                         detail::read_tracepoint_id(kTest, events, "sched_switch") == ::fixy::some(TracepointId{314}));
    CRUCIBLE_TEST_ASSERT(kTest, detail::read_tracepoint_id(kTest, events, "largest")
                                    == ::fixy::some(TracepointId{0xFFFFFFFEU}));
    constexpr ::fixy::FixedArray<::fixy::TextView, 7> kRefused{"absent",   "empty",     "no_id", "too_large",
                                                               "too_long", "no_number", ""};
    for (::fixy::TextView const event : kRefused) {
        CRUCIBLE_TEST_ASSERT(kTest, detail::read_tracepoint_id(kTest, events, event).is_none());
    }

    ::fixy::FixedArray<::fixy::AbsolutePath, 2> const no_events{::fixy::absolute_path("/sys/no-such-events"),
                                                                ::fixy::absolute_path("/no-root-holds-this/events")};
    for (::fixy::AbsolutePath const& absent : no_events) {
        CRUCIBLE_TEST_ASSERT(kTest, detail::open_events_directory_at(kTest, roots.ref(), absent).is_none());
    }
    ::fixy::check::pass(kTest, "  test_reads_the_number_of_a_tracepoint: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_perf_bpf_objects:\n");
    test_each_embedded_object();
    test_settle_refuses_an_outcome_past_the_bound();
    test_reads_the_number_of_a_tracepoint();
    ::fixy::check::pass(kTest, "test_perf_bpf_objects: all PASSED\n");
    return 0;
}
