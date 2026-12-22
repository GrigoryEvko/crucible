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
#include <crucible/perf/detail/BpfLoader.h>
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
void expect_bpf_object(::fixy::TextView name, detail::ForeignBytes bytes) noexcept {
    ::fixy::View<unsigned char const> const view = detail::view_bytes(bytes);
    CRUCIBLE_TEST_ASSERT(kTest, view.size() > 0);
    bool const is_bpf_object = view.window<kElfHeadBytes>(0).match(
        [](::fixy::View<unsigned char const, kElfHeadBytes> head) noexcept { return is_bpf_elf_head(head); },
        []() noexcept { return false; });
    CRUCIBLE_TEST_ASSERT(kTest, is_bpf_object);
    ::fixy::check::pass(kTest, "  {}: {} bytes\n", name, view.size());
}

// Each walk of the embedded objects gives each of its objects one time.
void test_each_embedded_object() {
    std::size_t objects = 0;
    auto const visit = [&objects](::fixy::TextView name, detail::ForeignBytes bytes) noexcept {
        expect_bpf_object(name, bytes);
        ++objects;
    };
    ::crucible::test::for_each_perf_object(visit);
    CRUCIBLE_TEST_ASSERT(kTest, objects == ::crucible::test::kPerfObjects);
    ::crucible::test::for_each_stub_object(visit);
    CRUCIBLE_TEST_ASSERT(kTest, objects == ::crucible::test::kPerfObjects + ::crucible::test::kStubObjects);
    ::fixy::check::pass(kTest, "  test_each_embedded_object: PASSED\n");
}

// An object of two link slots counts two outcomes.  A third settle gets false
// and counts no failure, so attach_failures() stays within its bound, and the
// process goes on.  A failed attach gives libbpf no link, so each settle takes
// the null link of a failure.
void test_settle_refuses_an_outcome_past_the_bound() {
    detail::BpfObject<2> object{};
    for (int turn = 0; turn < 3; ++turn) {
        CRUCIBLE_TEST_ASSERT(kTest, !object.settle(nullptr));
    }
    CRUCIBLE_TEST_ASSERT(kTest, object.attached().value() == 0 && object.attach_failures().value() == 2);
    ::fixy::check::pass(kTest, "  test_settle_refuses_an_outcome_past_the_bound: PASSED\n");
}

using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;

// The probe of a tracepoint reads the id file of the event beneath an events
// directory, and the directory opens beneath a root of the set.  A scratch
// directory beneath the tmp root stands for the events directory, so the test
// needs no tracefs and no capability.  An event with its id file reads as
// present.  An event with no id file, an events directory that does not exist
// beneath the sys root, and an events directory beneath no root of the set
// read as missing.
void test_tracepoint_probe_reads_beneath_a_root() {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    ::fixy::fs::TemporaryDirectory const events =
        std::move(::fixy::fs::mint_temporary_directory(kTest, roots.ref()).expect("the scratch directory opens"))
            .consume();
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::make_directory_at(kTest, events.ref(), "sched_switch").is_ok());
    bool const has_id_file = ::fixy::fs::mint_file_at<WriteTruncate>(kTest, events.ref(), "sched_switch/id")
                                 .match(
                                     [](::fixy::Linear<::fixy::fs::FileOf<WriteTruncate>> opened) noexcept {
                                         return std::move(opened).consume().is_open();
                                     },
                                     [](::foundation::os::Errno) noexcept { return false; });
    CRUCIBLE_TEST_ASSERT(kTest, has_id_file);
    ::fixy::AbsolutePath const scratch =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(events.path().view()))
            .expect("the path of the scratch directory passes the checks of a path");

    CRUCIBLE_TEST_ASSERT(kTest, detail::has_tracepoint_id(kTest, roots.ref(), scratch, "sched_switch"));
    CRUCIBLE_TEST_ASSERT(kTest, !detail::has_tracepoint_id(kTest, roots.ref(), scratch, "sched_wakeup"));
    CRUCIBLE_TEST_ASSERT(kTest, !detail::has_tracepoint_id(
                                    kTest, roots.ref(), ::fixy::absolute_path("/sys/no-such-events"), "sched_switch"));
    CRUCIBLE_TEST_ASSERT(kTest, !detail::has_tracepoint_id(kTest, roots.ref(),
                                                           ::fixy::absolute_path("/no-root-holds-this/events"),
                                                           "sched_switch"));
    ::fixy::check::pass(kTest, "  test_tracepoint_probe_reads_beneath_a_root: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_perf_bpf_objects:\n");
    test_each_embedded_object();
    test_settle_refuses_an_outcome_past_the_bound();
    test_tracepoint_probe_reads_beneath_a_root();
    ::fixy::check::pass(kTest, "test_perf_bpf_objects: all PASSED\n");
    return 0;
}
