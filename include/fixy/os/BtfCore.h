#pragma once

// The CO-RE resolver of fixy: the field offsets of the CO-RE relocations of a
// BPF object (fixy/os/BtfExt.h), from the type records of the object to the
// type records of the running kernel (fixy/os/Btf.h).
//
//   resolve_field_offset(local, relocation, target)
//       the byte offset of the field that the access string of a relocation
//       of the kind byte_offset names in the local records, and the byte
//       offset of the same field in the target records
//   patch_field_offset(pair, offset)
//       the instruction of a relocation with the target offset in place of
//       the local offset: the immediate of a load of a 64-bit immediate or of
//       an arithmetic instruction, or the offset of a load or a store
//
// The access string
//   An access string is indices joined by ':', such as "0:2:1".  The first
//   index steps over whole objects of the root type, as an index of a
//   pointer.  Each later index names a member of a struct or a union, or an
//   element of an array.  A member with no name, an embedded struct or
//   union, adds its offset and holds no name of its own.
//
// The match
//   The candidates in the target records are the types of the kind of the
//   local root with the same name before its flavor, the part before "___"
//   (the name "task_struct___old" is a flavor of "task_struct").  A
//   candidate matches when each named member of the access has a member of
//   the same name, also inside an embedded struct or union, with a
//   compatible type, and each array index lies inside its array.  Two
//   matches with different offsets are ambiguous.  The resolver follows the
//   rules of the CO-RE relocations of libbpf (relo_core.c), for the kind
//   byte_offset of a field that is no bit field.
//
// Each walk is bounded: an access holds at most kMostAccesses indices, an
// embedded member nests at most kMostAccesses deep, and the search of one
// relocation takes at most kMostSearchSteps steps over each candidate.  A
// search past one of the last two bounds gives search_too_long and never
// no_target, so a cycle of damaged records does not read as a field that the
// kernel lacks.  The resolver reads only records, so it allocates nothing.

#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfExt.h>
#include <foundation/core/Choice.h>

#include <cstddef>
#include <cstdint>

namespace fixy::btf {

// The most indices of an access string, and the deepest nest of embedded
// members: BPF_CORE_SPEC_MAX_LEN of libbpf.
inline constexpr std::size_t kMostAccesses = 64;

// The most steps of the search of one relocation, over each candidate: one
// for each member that it reads, and one for each byte of a name that it
// reads for a flavor.  The nest alone does not bound the search: a struct
// with two embedded members of its own type doubles the search at each level.
// No struct that a compiler writes holds itself, but the records are data
// from outside.
inline constexpr std::uint32_t kMostSearchSteps = std::uint32_t{1} << 17U;

// The reason that a relocation has no field offset.
enum class CoreRefusal : std::uint8_t {
    kind_not_supported = 1,
    bad_access_string,
    access_too_long,
    unnamed_root,
    access_past_the_type,
    bit_field,
    no_target,
    ambiguous_target,
    offset_past_the_word,
    instruction_of_no_offset,
    local_offset_differs,
    field_size_differs,
    search_too_long,
};

// The offset and the size in bytes of a field in the local records and in
// the target records.
struct FieldOffset {
    std::uint32_t local = 0;
    std::uint32_t target = 0;
    std::uint64_t local_size = 0;
    std::uint64_t target_size = 0;
};

// The instruction of a relocation, and the next instruction, which is the
// second half of a load of a 64-bit immediate.  For each other instruction
// the patch keeps the second instruction as it is.
struct InstructionPair {
    ::fixy::bpf::Instruction first{};
    ::fixy::bpf::Instruction second{};
};

// The field offsets of relocation, from local to target.  Complexity: linear
// in the types of target for the candidates, and in the members that each
// match reads.
[[nodiscard]] ::foundation::core::Result<FieldOffset, CoreRefusal>
resolve_field_offset(TypeRecords const& local, CoreRelocation const& relocation, TypeRecords const& target) noexcept;

// pair with offset.target in place of offset.local.  The instruction must hold
// the local offset, and a load or a store must read or write a field of one
// size in both records, so the patch changes no other bit.
[[nodiscard]] ::foundation::core::Result<InstructionPair, CoreRefusal>
patch_field_offset(InstructionPair pair, FieldOffset const& offset) noexcept;

}  // namespace fixy::btf
