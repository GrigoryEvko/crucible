// The dispatch of each family of recorded operators, compiled one time for the
// dispatch library.
//
// A recording kernel gives its operation to append_trace_entry, one function for
// each operator of the same family (KernelFamily of record_kernel.h).  The 96 shards
// of register.cpp hold the kernels of the 3110 operators, and those kernels have
// about seventy families.  This file compiles the function of each family, so no
// shard compiles the dispatch of a Vigil.
//
// The rows and the signatures of the operators give the list of the families.
// register_aten_ops names each operator struct one time, and FamilyRegistrar reads
// the family of each one.  A family that this file does not hold is an undefined
// symbol at the link of the dispatch library, so no kernel can lack its function.
//
// Parts
//
// The build compiles this file one time for each part, so no part is the last unit
// of a wide build.  vessel/torch/CMakeLists.txt gives each compile
// CRUCIBLE_VESSEL_FAMILY_PARTS, the number of parts, and
// CRUCIBLE_VESSEL_FAMILY_PART, the index of its part.  part_of_family() gives each
// family exactly one part.

#if !defined(CRUCIBLE_VESSEL_FAMILY_PART) || !defined(CRUCIBLE_VESSEL_FAMILY_PARTS)
#error "a compile of record_families.cpp needs CRUCIBLE_VESSEL_FAMILY_PART and CRUCIBLE_VESSEL_FAMILY_PARTS"
#endif

#include "aten_op_registrations.h"
#include "record_dispatch.h"
#include "record_kernel.h"

#include <fixy/Core.h>
#include <foundation/Brand.h>

#include <cstdint>

namespace crucible::vessel {
namespace {

inline constexpr std::uint32_t kPartCount = CRUCIBLE_VESSEL_FAMILY_PARTS;
inline constexpr std::uint32_t kPart = CRUCIBLE_VESSEL_FAMILY_PART;

static_assert(kPart < kPartCount, "the index of the part of record_families.cpp is not less than the number of parts");

// The part of a family.  Two families that differ in one constant by one go to
// different parts, so each part gets some of the expensive families, such as those
// that fold an overflow digest.
[[nodiscard]] consteval std::uint32_t part_of_family(KernelFamily const& family) {
    return (family.capacity + (family.is_mutable ? 1U : 0U) + (family.is_foreach ? 1U : 0U)
            + (family.may_overflow ? 1U : 0U))
         % kPartCount;
}

// A function as a template argument.  A type that names it makes the compiler give
// the body of the function here, and the program holds no address of it.
template <auto kFunction>
struct NamedFunction final {};

// The function of a family.
template <KernelFamily kFamily>
using FunctionOfFamily =
    NamedFunction<&append_trace_entry<kFamily.is_mutable, kFamily.is_foreach, kFamily.capacity, kFamily.may_overflow,
                                      SlotsLent<::foundation::brand::DefaultBrand>>>;

// Takes each operator struct from register_aten_ops, and names the function of its
// family when the family goes to this part.
struct FamilyRegistrar {
    template <std::uint32_t TableIndex, class Op>
    void add() {
        constexpr KernelFamily family = kernel_family_v<TableIndex, call_signature<Op>>;
        if constexpr (part_of_family(family) == kPart) {
            using Function [[maybe_unused]] = FunctionOfFamily<family>;
        }
    }
};

// The compiler gives the body of register_aten_ops for the registrar here, so it
// gives each function of the part.  No code calls that body.
using FunctionsOfPart [[maybe_unused]] = NamedFunction<&register_aten_ops<FamilyRegistrar>>;

}  // namespace
}  // namespace crucible::vessel
