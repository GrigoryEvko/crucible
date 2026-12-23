#pragma once

// The CO-RE resolver of fixy: the field offsets of the CO-RE relocations of a
// BPF object (fixy/os/BtfExt.h), from the type records of the object to the
// type records of the running kernel (fixy/os/Btf.h).
//
//   TargetRecords::order(alloc, records)
//       the target records with their types in the order of their names, for
//       each relocation of a load
//   read_kernel_target_records(io, block, alloc)
//       the same of the records of the running kernel
//   resolve_field_offset(local, relocation, target)
//       the byte offset of the field that the access string of a relocation
//       of the kind byte_offset names in the local records, and the byte
//       offset of the same field in the target records
//   patch_field_offset(pair, offset)
//       the instruction of a relocation with the target offset in place of
//       the local offset: the immediate of a load of a 64-bit immediate or of
//       an arithmetic instruction, or the offset of a load or a store
//   name_field(local, relocation)
//       the record and the field that a relocation reads, such as
//       "task_struct.pid", for the report of a refusal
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
// The size of a field (FieldFit)
//   A program is compiled for the size of the local field.  When the target
//   field has another size, a load or a store through memory takes the size of
//   the target, if both fields are pointers or both are integers with no
//   signed encoding.  The load then extends the value with zeros, so the
//   program reads the right value.  Each other pair of sizes is refused.
//   This is the rule of libbpf 1.6.3 (bpf_core_calc_relo and
//   bpf_core_patch_insn), and libbpf writes a call that the verifier refuses
//   where the resolver gives a refusal.
//
//   No supported kernel is known that needs this rule.  The fields of the
//   perf objects have one size in each version that was read, with gaps
//   between them: the socket state in 5.6, 5.10, 5.18, 6.12 and 6.17, the
//   scheduler tracepoints in 5.5, 5.10 and 7.2, the syscall tracepoints in
//   5.8, 5.12 and 5.18, rss_stat in 5.6 and 7.2, the ids of task_struct in
//   5.15, 6.6, 6.12 and 6.17, the steal time in 5.8, 6.1, 6.6 and 6.17, and
//   the softirq vector in 5.8 and 7.2.
//
//   The resolver is narrower than libbpf in three cases, where libbpf loads a
//   program that can read wrong bytes with no error:
//   - An immediate holds the offset of a field that the program copies with a
//     fixed count of bytes.  libbpf does not compare the sizes there.  The
//     resolver refuses a field of another size, and an array that is shorter
//     or has elements of another size.  A longer array of the same elements is
//     accepted.
//   - A field that is a struct or a union, or an array of them, is refused.
//     Its members can move at the same size, and a copy of its bytes does not
//     follow them.  A read of one member has a relocation of its own.
//   - A load that extends the sign, and an atomic access, keep their size.
//
// Each walk is bounded: an access holds at most kMostAccesses indices, an
// embedded member nests at most kMostAccesses deep, and the search of one
// relocation takes at most kMostSearchSteps steps over each candidate.  A
// search past one of the last two bounds gives search_too_long and never
// no_target, so a cycle of damaged records does not read as a field that the
// kernel lacks.  The resolver reads only records, so it allocates nothing.
// Only the order of the target records takes storage, one time for each
// target.

#include <fixy/os/Bpf.h>
#include <fixy/os/Btf.h>
#include <fixy/os/BtfExt.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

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

// The most bytes of the names that the order of the target records reads, over
// each type.  The names of a kernel are some million bytes.  Two types can
// share one name, so the size of the records alone does not bound the read.
inline constexpr std::uint64_t kMostNameBytes = std::uint64_t{1} << 26U;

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
    field_of_members,
    access_size_differs,
};

// What a program that is compiled for the local field finds at the target
// field.
enum class FieldFit : std::uint8_t {
    // Other bytes: the sizes differ and no load gives the right value, or the
    // target array is shorter or has elements of another size.
    differs = 0,
    // Each byte of the local field: the sizes are equal, or the target array
    // is longer and has the same elements.
    same,
    // The same value in another size: two pointers, or two integers with no
    // signed encoding.  A load of the target size extends it with zeros.
    zero_extends,
};

// The offset and the size in bytes of a field in the local records and in
// the target records.  The size of an array is the size of all its elements.
struct FieldOffset {
    std::uint32_t local = 0;
    std::uint32_t target = 0;
    std::uint64_t local_size = 0;
    std::uint64_t target_size = 0;
    FieldFit fit = FieldFit::differs;
};

// The name of a field and of the record that holds it.
using FieldName = ::foundation::core::FixedText<160>;

// A type of the target records, with the hash of its name before its flavor.
struct NamedType {
    std::uint32_t name_hash = 0;
    TypeId id{0};
};

// The type records of a target, with its types in the order of the hashes of
// their names.  A load resolves each relocation against the same records, and
// this order gives the types of a name with no walk of all types.  Two types of
// one hash stand in the order of their ids, so a search finds them in the order
// of the records.  Only order makes one.
class TargetRecords {
public:
    // records with the order of its types, with the storage of the allocation
    // capability.  No storage gives enomem, and names of more than
    // kMostNameBytes bytes in total give e2big.  The result is a Result of the
    // class, so order is a template, as TypeRecords::read is.  Complexity:
    // linear in the types and in the bytes of their names.
    template <::foundation::core::AllocationCapability Marker>
    [[nodiscard]] static auto order(Marker alloc, TypeRecords records) noexcept;

    TargetRecords(TargetRecords&&) noexcept = default;
    TargetRecords& operator=(TargetRecords&&) noexcept = default;
    TargetRecords(TargetRecords const&) = delete("a TargetRecords owns the storage of its records");
    TargetRecords& operator=(TargetRecords const&) = delete("a TargetRecords owns the storage of its records");
    ~TargetRecords() = default;

    // The type records, in the order of the ids.
    [[nodiscard]] TypeRecords const& peek() const& noexcept { return records_; }
    void peek() const&& = delete("the records of a temporary object end at the end of the full expression");

    // The types whose name before its flavor has the hash of the bytes name, in
    // the order of their ids.  They hold each type of that name.  Another name
    // can have the same hash, so the caller compares the name of each one.
    // Complexity: linear in name, and logarithmic in the types.
    [[nodiscard]] ::foundation::core::View<NamedType const>
    candidates(::foundation::core::View<std::uint8_t const> name) const noexcept;

    // The first type of kind and name, or no value: the answer of
    // TypeRecords::find.  Complexity: linear in name and in the types of its
    // hash, and logarithmic in the types.
    [[nodiscard]] ::foundation::core::Option<TypeId> find(Kind kind, ::foundation::core::TextView name) const noexcept;

private:
    explicit TargetRecords(TypeRecords&& records, ::foundation::core::HeapArray<NamedType>&& names) noexcept
        : records_{std::move(records)}, names_{std::move(names)} {}

    [[nodiscard]] static ::foundation::core::Result<::foundation::core::HeapArray<NamedType>, ::foundation::os::Errno>
    order_names_(::foundation::core::Alloc alloc, TypeRecords const& records) noexcept;

    // The types of the hash name_hash.
    [[nodiscard]] ::foundation::core::View<NamedType const> types_of_hash_(std::uint32_t name_hash) const noexcept;

    TypeRecords records_;
    ::foundation::core::HeapArray<NamedType> names_{};
};

template <::foundation::core::AllocationCapability Marker>
auto TargetRecords::order(Marker alloc, TypeRecords records) noexcept {
    return order_names_(alloc, records).map([&records](::foundation::core::HeapArray<NamedType> names) noexcept {
        return TargetRecords{std::move(records), std::move(names)};
    });
}

// The type records of the running kernel in the order of their names.  A
// failed read gives its error, and a failed order gives the step order.
// Complexity: linear in the size of the file.
[[nodiscard]] ::foundation::core::Result<TargetRecords, KernelRecordsError>
read_kernel_target_records(::foundation::core::IO io, ::foundation::core::Block block,
                           ::foundation::core::Alloc alloc) noexcept;

// The field offsets of relocation, from local to target.  Complexity:
// logarithmic in the types of target, linear in the types of the name of the
// root, and in the members that each match reads.
[[nodiscard]] ::foundation::core::Result<FieldOffset, CoreRefusal>
resolve_field_offset(TypeRecords const& local, CoreRelocation const& relocation, TargetRecords const& target) noexcept;

// pair with offset.target in place of offset.local.  The instruction must hold
// the local offset.  For a field of the fit zero_extends, a load or a store
// must have the local size, and it takes the target size.  Each other
// instruction needs the fit same, and the patch changes no other bit.  The
// second instruction changes only for a load of a 64-bit immediate.
[[nodiscard]] ::foundation::core::Result<::fixy::bpf::InstructionPair, CoreRefusal>
patch_field_offset(::fixy::bpf::InstructionPair pair, FieldOffset const& offset) noexcept;

// The name of the field that relocation reads in the local records: the name
// of the root type, then ".member" for each named member and "[index]" for
// each element.  A name that does not fit gives access_too_long.  Complexity:
// linear in the characters.
[[nodiscard]] ::foundation::core::Result<FieldName, CoreRefusal> name_field(TypeRecords const& local,
                                                                            CoreRelocation const& relocation) noexcept;

}  // namespace fixy::btf
