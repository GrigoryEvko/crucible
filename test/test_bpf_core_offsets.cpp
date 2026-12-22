// Each CO-RE relocation of each embedded perf object resolves against the
// type records of the running kernel.
//
// The test reads the type records and the relocations of each object
// (bpf_core_objects.h), and the type records of the running kernel
// (/sys/kernel/btf/vmlinux).  It resolves each relocation of each program
// section with fixy/os/BtfCore.h, and it patches the instruction of the
// relocation with the offset of the kernel.  Each relocation must resolve and
// each patch must take, so a kernel that lacks a field or gives it a size that
// no instruction can adapt, or a relocation of another kind, fails the test.
// The failure names the field and both sizes.  Each object of the list holds
// at least one relocation, so an object that loses its relocations fails the
// test too.  The test loads no program.
//
// The test does not prove that an offset is right, because it has no second
// source for the offsets of the kernel.  test_bpf_core_against_libbpf.cpp and
// test_bpf_core_known_answers.cpp have one.
//
// A host with no type records of the kernel, or with none that the process
// can open, skips the test with the exit code of skipped_test.h.  Each other
// error of the read fails it, so a refusal by the reader is no skip.

#include <crucible/perf/detail/BpfLoader.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfCore.h>
#include <foundation/effects/Effect.h>

#include "bpf_core_objects.h"
#include "skipped_test.h"

#include <cstddef>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace perf = crucible::perf::detail;

namespace {

namespace btf = ::fixy::btf;

using ::crucible::test::PlacedRelocation;
using Errno = ::foundation::os::Errno;

// Ends the test with the field that the resolver refuses.  The sizes are 0
// for a field that the kernel lacks.
[[noreturn]] void refuse_field(::fixy::TextView object, btf::FieldName const& field, btf::FieldOffset const& offset,
                               btf::CoreRefusal refusal) noexcept {
    ::fixy::report(::fixy::Sink::Err, "  {}: {} of {} bytes, and of {} bytes in the kernel, gives the refusal {}\n",
                   object, field.view(), offset.local_size, offset.target_size, std::to_underlying(refusal));
    ::fixy::fatal("each relocation of a perf object resolves against the running kernel");
}

// Resolves and patches each relocation of the object of name.
void expect_resolved_object(::fixy::TextView name, perf::ForeignBytes bytes, btf::TypeRecords const& kernel) noexcept {
    ::crucible::test::CoreObject const object = ::crucible::test::read_core_object(bytes);
    std::size_t relocations = 0;
    std::size_t moved = 0;
    ::crucible::test::for_each_relocation(object, [&](PlacedRelocation placed) noexcept {
        btf::FieldName const field =
            btf::name_field(object.local, placed.relocation).expect("each relocation names a field");
        btf::FieldOffset const offset = btf::resolve_field_offset(object.local, placed.relocation, kernel)
                                            .match([](btf::FieldOffset resolved) noexcept { return resolved; },
                                                   [&](btf::CoreRefusal refusal) noexcept -> btf::FieldOffset {
                                                       refuse_field(name, field, btf::FieldOffset{}, refusal);
                                                   });
        btf::patch_field_offset(placed.instructions, offset)
            .match([](::fixy::bpf::InstructionPair) noexcept {},
                   [&](btf::CoreRefusal refusal) noexcept { refuse_field(name, field, offset, refusal); });
        ++relocations;
        if (offset.target != offset.local) ++moved;
    });
    CRUCIBLE_TEST_ASSERT(kTest, relocations >= 1);
    ::fixy::check::pass(kTest, "  {}: {} relocations, {} with a moved offset\n", name, relocations, moved);
}

// True when error says that the host gives the process no type records of the
// kernel: the file is absent, or the process has no right to open it.  Each
// other error, such as a refusal of the records by the reader, is a failure
// of the subject of the test.
[[nodiscard]] bool is_host_without_records(btf::KernelRecordsError const& error) noexcept {
    return error.step == btf::KernelRecordsStep::open
        && (error.error == Errno::enoent || error.error == Errno::eacces || error.error == Errno::eperm);
}

void test_only_an_absent_file_skips() {
    using Step = btf::KernelRecordsStep;
    auto const skips = [](Step step, Errno error) noexcept {
        return is_host_without_records(btf::KernelRecordsError{.step = step, .error = error});
    };
    CRUCIBLE_TEST_ASSERT(kTest, skips(Step::open, Errno::enoent) && skips(Step::open, Errno::eacces)
                                    && skips(Step::open, Errno::eperm));
    CRUCIBLE_TEST_ASSERT(kTest, !skips(Step::open, Errno::eio) && !skips(Step::read, Errno::eacces)
                                    && !skips(Step::growth, Errno::enomem) && !skips(Step::records, Errno::enoent));
    ::fixy::check::pass(kTest, "  test_only_an_absent_file_skips: PASSED\n");
}

// The type records of the running kernel, or no value for a host that gives
// none, with one line that says why.  Each other error ends the test.
[[nodiscard]] ::fixy::Option<btf::TypeRecords> kernel_records() noexcept {
    auto const caps = kTest.cap();
    return btf::read_kernel_type_records(caps.io, caps.block, caps.alloc)
        .match([](btf::TypeRecords records) noexcept { return ::fixy::some(std::move(records)); },
               [](btf::KernelRecordsError error) noexcept {
                   ::fixy::report(::fixy::Sink::Err, "  {}: the step {} gives the errno {} and the refusal {}\n",
                                  btf::kKernelRecordsPath.view(), std::to_underlying(error.step),
                                  std::to_underlying(error.error), std::to_underlying(error.refusal));
                   if (!is_host_without_records(error)) {
                       ::fixy::fatal("the reader reads the type records that the kernel gives");
                   }
                   return ::fixy::Option<btf::TypeRecords>{};
               });
}

void test_each_relocation_resolves_against_the_kernel(btf::TypeRecords const& kernel) {
    CRUCIBLE_TEST_ASSERT(kTest, kernel.find(btf::Kind::structure, "task_struct").is_some());
    ::crucible::test::for_each_core_object([&kernel](::fixy::TextView name, perf::ForeignBytes bytes) noexcept {
        expect_resolved_object(name, bytes, kernel);
    });
    ::fixy::check::pass(kTest, "  test_each_relocation_resolves_against_the_kernel: {} types of the kernel\n",
                        kernel.count());
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_core_offsets:\n");
    test_only_an_absent_file_skips();
    ::fixy::Option<btf::TypeRecords> kernel = kernel_records();
    if (kernel.is_none()) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the host gives the process no type records of the kernel\n");
        return ::crucible::test::kSkippedExit;
    }
    test_each_relocation_resolves_against_the_kernel(std::move(kernel).expect("the kernel gave its records"));
    ::fixy::check::pass(kTest, "test_bpf_core_offsets: all PASSED\n");
    return 0;
}
