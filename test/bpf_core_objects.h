#pragma once

// The perf objects that hold CO-RE relocations, and the walk over their
// relocations, for the tests of the CO-RE resolver (fixy/os/BtfCore.h):
//   test_bpf_core_offsets.cpp           against the running kernel
//   test_bpf_core_known_answers.cpp     against a fixed set of type records
//   test_bpf_core_against_libbpf.cpp    against the answers of libbpf
//
// The BPF compiler writes a relocation of the kind byte_offset for each read
// of a field of a kernel struct (BPF_CORE_READ and the __builtin_preserve_
// access_index of the perf programs).  An object holds its type records in
// .BTF and its relocations in .BTF.ext.

#include <crucible/perf/detail/BpfLoader.h>
#include <fixy/Core.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfCore.h>
#include <fixy/os/BtfExt.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/AbiRecords.h>
#include <foundation/os/Elf.h>

#include "bpf_object_reader.h"

#include <cstdint>
#include <utility>

namespace crucible::test {

// The parts of an object that the resolver reads.
struct CoreObject {
    elf::ElfImage image;
    ::fixy::btf::TypeRecords local;
    ::fixy::btf::ExtRecords ext;
};

// A relocation, the section of its instruction, and that instruction with the
// next one.
struct PlacedRelocation {
    elf::SectionIndex section{0};
    ::fixy::btf::CoreRelocation relocation{};
    ::fixy::bpf::InstructionPair instructions{};
};

// True when each bit of left and right is the same.
[[nodiscard]] inline bool is_same_instruction(::fixy::bpf::Instruction left, ::fixy::bpf::Instruction right) noexcept {
    return left.opcode == right.opcode && left.registers == right.registers && left.offset == right.offset
        && left.immediate == right.immediate;
}

// The parts of an embedded object.  An object with no .BTF or no .BTF.ext, or
// with records that break the format, ends the test.
[[nodiscard]] inline CoreObject read_core_object(::crucible::perf::detail::ForeignBytes bytes) noexcept {
    elf::ElfImage const image = object_image(::crucible::perf::detail::view_bytes(bytes));
    return CoreObject{
        .image = image,
        .local = ::fixy::btf::TypeRecords::read(::foundation::effects::testing::test().alloc,
                                                section_named(image, ".BTF").expect("each object holds .BTF"))
                     .expect("the section .BTF of each object follows the format"),
        .ext = ::fixy::btf::ExtRecords::read(section_named(image, ".BTF.ext").expect("each object holds .BTF.ext"))
                   .expect("the section .BTF.ext of each object follows the format")};
}

// Calls visit(relocation) for each CO-RE relocation of each program section
// of object.  An instruction past the end of its section reads as the zero
// instruction, which each patch refuses.  Complexity: linear in the sections
// and the relocations.
template <class Visit>
void for_each_relocation(CoreObject const& object, Visit visit) noexcept {
    for (std::uint32_t index = 0; index < object.image.section_count(); ++index) {
        elf::SectionHeader const section = section_at(object.image, elf::SectionIndex{index});
        if (!elf::has_flag(section, elf::SectionFlag::instructions)) continue;
        ObjectBytes const name = object.image.section_name(section).expect("each section has its name");
        ::fixy::Option<::fixy::btf::RecordRun> found =
            object.ext.run_of(::fixy::btf::ExtPart::relocations, object.local, name);
        if (found.is_none()) continue;
        ::fixy::btf::RecordRun const run = std::move(found).expect("the section has its relocations");
        ObjectBytes const text = bytes_of(object.image, section);
        auto const instruction_at = [text](std::uint64_t offset) noexcept {
            return ::foundation::os::read_record<::fixy::bpf::Instruction>(text, offset)
                .value_or(::fixy::bpf::Instruction{});
        };
        for (std::uint32_t record = 0; record < run.count; ++record) {
            ::fixy::btf::CoreRelocation const relocation =
                ::fixy::btf::record_at<::fixy::btf::CoreRelocation>(run, record)
                    .expect("the run holds its relocations");
            std::uint64_t const offset = relocation.instruction_offset;
            visit(PlacedRelocation{
                .section = elf::SectionIndex{index},
                .relocation = relocation,
                .instructions = {.first = instruction_at(offset),
                                 .second = instruction_at(offset + sizeof(::fixy::bpf::Instruction))}});
        }
    }
}

// Calls visit(name, bytes) for each perf object that holds a CO-RE
// relocation.
template <class Visit>
void for_each_core_object(Visit visit) noexcept {
    namespace perf = ::crucible::perf::detail;
    visit(::fixy::TextView{"sense_hub"}, perf::sense_hub_bpf_object());
    visit(::fixy::TextView{"sched_switch"}, perf::sched_switch_bpf_object());
    visit(::fixy::TextView{"sched_tp_btf"}, perf::sched_tp_btf_bpf_object());
    visit(::fixy::TextView{"pmu_sample"}, perf::pmu_sample_bpf_object());
    visit(::fixy::TextView{"lock_contention"}, perf::lock_contention_bpf_object());
    visit(::fixy::TextView{"syscall_latency"}, perf::syscall_latency_bpf_object());
    visit(::fixy::TextView{"steal_clock"}, perf::steal_clock_bpf_object());
}

}  // namespace crucible::test
