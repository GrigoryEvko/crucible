// Each CO-RE relocation of each embedded perf object resolves against the
// type records of the running kernel.
//
// The BPF compiler writes a relocation of the kind byte_offset for each read
// of a field of a kernel struct (BPF_CORE_READ and the __builtin_preserve_
// access_index of the perf programs).  The test reads the type records of
// each object (.BTF), its relocations (.BTF.ext) and the type records of the
// running kernel (/sys/kernel/btf/vmlinux).  It resolves each relocation of
// each program section with fixy/os/BtfCore.h, and it patches the
// instruction of the relocation with the offset of the kernel.  Each
// relocation must resolve and each patch must take, so a struct of the kernel
// that moves a field, or a relocation of another kind, fails the test.  Each
// object of the list holds at least one relocation, so an object that loses
// its relocations fails the test too.  The test loads no program.
//
// The test does not prove that an offset is right: it has no second source
// for the offsets of the kernel.
//
// A host with no type records of the kernel, or with none that the process
// can open, skips the test with the exit code of skipped_test.h.  Each other
// error of the read fails it, so a refusal by the reader is no skip.

#include <crucible/perf/detail/BpfLoader.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfCore.h>
#include <fixy/os/BtfExt.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/AbiRecords.h>

#include "bpf_object_reader.h"
#include "skipped_test.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace perf = crucible::perf::detail;

namespace {

namespace btf = ::fixy::btf;
namespace bpf = ::fixy::bpf;
namespace elf = ::foundation::os::elf;

using ::crucible::test::ObjectBytes;
using Errno = ::foundation::os::Errno;

// The counts of the relocations of one object, and of those whose offset in
// the kernel differs from the offset of the object.
struct Counted {
    std::size_t relocations = 0;
    std::size_t moved = 0;
};

// The instruction at byte offset of text, or the zero instruction past its
// end, which the patch of a load of a 64-bit immediate refuses.
[[nodiscard]] bpf::Instruction instruction_at(ObjectBytes text, std::uint64_t offset) noexcept {
    return ::foundation::os::read_record<bpf::Instruction>(text, offset).value_or(bpf::Instruction{});
}

// Resolves and patches each relocation of the section of the object image
// with the records local and ext.
[[nodiscard]] Counted resolve_section(elf::ElfImage const& image, elf::SectionHeader const& section,
                                      btf::TypeRecords const& local, btf::ExtRecords const& ext,
                                      btf::TypeRecords const& kernel) noexcept {
    Counted counted{};
    ObjectBytes const name = image.section_name(section).expect("each section of the object has its name");
    ::fixy::Option<btf::RecordRun> found = ext.run_of(btf::ExtPart::relocations, local, name);
    if (found.is_none()) return counted;
    btf::RecordRun const run = std::move(found).expect("the section has its relocations");
    ObjectBytes const text = ::crucible::test::bytes_of(image, section);
    for (std::uint32_t index = 0; index < run.count; ++index) {
        btf::CoreRelocation const relocation =
            btf::record_at<btf::CoreRelocation>(run, index).expect("the run holds its relocations");
        btf::FieldOffset const offset =
            btf::resolve_field_offset(local, relocation, kernel)
                .match([](btf::FieldOffset resolved) noexcept { return resolved; },
                       [&relocation](btf::CoreRefusal refusal) noexcept -> btf::FieldOffset {
                           ::fixy::report(::fixy::Sink::Err,
                                          "  the relocation at byte {} of the root type {} gives the refusal {}\n",
                                          relocation.instruction_offset, relocation.type, std::to_underlying(refusal));
                           ::fixy::fatal("each relocation of a perf object resolves against the running kernel");
                       });
        btf::InstructionPair const pair{.first = instruction_at(text, relocation.instruction_offset),
                                        .second =
                                            instruction_at(text, std::uint64_t{relocation.instruction_offset} + 8)};
        CRUCIBLE_TEST_ASSERT(kTest, btf::patch_field_offset(pair, offset).is_ok());
        ++counted.relocations;
        if (offset.target != offset.local) ++counted.moved;
    }
    return counted;
}

// Resolves each relocation of each program section of the object of name.
void expect_resolved_object(::fixy::TextView name, perf::ForeignBytes bytes, btf::TypeRecords const& kernel) noexcept {
    elf::ElfImage const image = ::crucible::test::object_image(perf::view_bytes(bytes));
    btf::TypeRecords const local =
        btf::TypeRecords::read(::foundation::effects::testing::test().alloc,
                               ::crucible::test::section_named(image, ".BTF").expect("each object holds .BTF"))
            .expect("the section .BTF of each object follows the format");
    btf::ExtRecords const ext =
        btf::ExtRecords::read(::crucible::test::section_named(image, ".BTF.ext").expect("each object holds .BTF.ext"))
            .expect("the section .BTF.ext of each object follows the format");
    Counted counted{};
    for (std::uint32_t index = 0; index < image.section_count(); ++index) {
        elf::SectionHeader const section = ::crucible::test::section_at(image, elf::SectionIndex{index});
        if (!elf::has_flag(section, elf::SectionFlag::instructions)) continue;
        Counted const one = resolve_section(image, section, local, ext, kernel);
        counted.relocations += one.relocations;
        counted.moved += one.moved;
    }
    CRUCIBLE_TEST_ASSERT(kTest, counted.relocations >= 1);
    ::fixy::check::pass(kTest, "  {}: {} relocations, {} with a moved offset\n", name, counted.relocations,
                        counted.moved);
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
    expect_resolved_object("sense_hub", perf::sense_hub_bpf_object(), kernel);
    expect_resolved_object("sched_switch", perf::sched_switch_bpf_object(), kernel);
    expect_resolved_object("sched_tp_btf", perf::sched_tp_btf_bpf_object(), kernel);
    expect_resolved_object("pmu_sample", perf::pmu_sample_bpf_object(), kernel);
    expect_resolved_object("lock_contention", perf::lock_contention_bpf_object(), kernel);
    expect_resolved_object("syscall_latency", perf::syscall_latency_bpf_object(), kernel);
    expect_resolved_object("steal_clock", perf::steal_clock_bpf_object(), kernel);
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
