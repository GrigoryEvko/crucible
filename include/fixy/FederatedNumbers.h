#pragma once

// The roster of the federated family: one number for each type of the base
// that a federated identity can hold.  A federated identity is an org id of
// fixy/Federation.h, and the key of a computation that peers share
// (crucible/cipher/ComputationCacheFederation.h).  The key reads the
// numbered image of the function and of each argument type
// (foundation/reflect/NumberedId.h), and an argument type can wrap its value
// in the wrappers of the canonical order (fixy/CanonicalOrder.h), with a tag
// of fixy/Tags.h and a predicate of fixy/Predicates.h.  A class of the base
// cannot take a number of a caller, so the roster gives each such type its
// number here.
//
// The numbers of the roster are at or above federation_number_base, and the
// family refuses a number at or above it that an annotation declares, so a
// type of a caller never takes the number of a row.
//
// The roster is append-only.  A row keeps its number for ever: a new type
// takes a new row with the next free number of its block, and no row moves
// to another number, takes the number of another row, or goes.  Two builds
// that disagree on one number give two keys for one computation, and the
// cache of the federation stops being shared.  test_federated_numbers pins
// the number of each row, so a reorder or a reuse of a number fails it, and
// it checks by reflection that each tag, each predicate class and each
// canonical wrapper has a row.
//
// The federated row hash of a type is the numbered id of its federated form
// in this family: the type with each effect row in its canonical form
// (canonical_row_t of foundation/effects/Row.h), and with the tags of each
// PermSet in the order of their numbered ids.  So two spellings of one row
// and two orders of one set of tags give one hash, and a rename gives one
// hash too.  The in-process row hash of foundation/diag/RowHash.h reads
// reflected names, and it never leaves the process.  A key that a peer of
// another toolchain can read is federation_key_with_toolchain below.
//
// The blocks:
//   base + 1 to 99      the effect row, the canonical wrappers and the
//                       permission set, with the parts that their aliases
//                       name
//   base + 100 to 299   the tags of fixy/Tags.h
//   base + 300 to 499   the predicate classes of fixy/Predicates.h

#include <fixy/Bands.h>
#include <fixy/CanonicalOrder.h>
#include <fixy/Predicates.h>
#include <fixy/Qtt.h>
#include <fixy/Refined.h>
#include <fixy/Secret.h>
#include <fixy/Stale.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <foundation/algebra/Graded.h>
#include <foundation/algebra/lattices/QttSemiring.h>
#include <foundation/effects/Computation.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/PermSet.h>
#include <foundation/reflect/Mix.h>
#include <foundation/reflect/NumberedId.h>
#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <cstdint>
#include <meta>

namespace fixy::federation {

// The block of the numbers of the roster: the block of a roster of
// foundation/reflect/NumberedId.h.  A number that a class of a caller
// declares stays below it.
inline constexpr std::uint64_t federation_number_base = ::foundation::reflect::roster_block_base;

namespace detail::federated_numbers {

namespace lat = ::foundation::algebra::lattices;
namespace src = ::fixy::tags::source;
namespace trust = ::fixy::tags::trust;
namespace access = ::fixy::tags::access;
namespace policy = ::fixy::tags::secret_policy;

using entry = ::foundation::reflect::numbered_entry;
inline constexpr std::uint64_t base = federation_number_base;

inline constexpr entry roster[] = {
    // The effect row and the canonical wrappers.
    {.entity = ^^::foundation::effects::Row, .number = base + 1},
    {.entity = ^^::foundation::effects::Computation, .number = base + 2},
    {.entity = ^^::foundation::algebra::Graded, .number = base + 3},
    {.entity = ^^::fixy::BandDoor, .number = base + 4},
    {.entity = ^^lat::DetSafeLattice::At, .number = base + 5},
    {.entity = ^^lat::ToleranceLattice::At, .number = base + 6},
    {.entity = ^^lat::VendorLattice::At, .number = base + 7},
    {.entity = ^^lat::ResidencyHeatLattice::At, .number = base + 8},
    {.entity = ^^lat::CipherTierLattice::At, .number = base + 9},
    {.entity = ^^lat::AllocClassLattice::At, .number = base + 10},
    {.entity = ^^lat::WaitLattice::At, .number = base + 11},
    {.entity = ^^::fixy::Stale, .number = base + 12},
    {.entity = ^^::fixy::Tagged, .number = base + 13},
    {.entity = ^^::fixy::Refinement, .number = base + 14},
    {.entity = ^^::fixy::Secret, .number = base + 15},
    {.entity = ^^::fixy::Qtt, .number = base + 16},
    {.entity = ^^::foundation::permissions::PermSet, .number = base + 17},
    {.entity = ^^lat::QttGrade, .number = base + 18},

    // The tags of fixy/Tags.h.
    {.entity = ^^src::FromUser, .number = base + 100},
    {.entity = ^^src::FromDb, .number = base + 101},
    {.entity = ^^src::FromConfig, .number = base + 102},
    {.entity = ^^src::FromInternal, .number = base + 103},
    {.entity = ^^src::External, .number = base + 104},
    {.entity = ^^src::ABIBoundary, .number = base + 105},
    {.entity = ^^src::Sanitized, .number = base + 106},
    {.entity = ^^src::FormatVersion, .number = base + 107},
    {.entity = ^^src::Loaded, .number = base + 108},
    {.entity = ^^src::Interned, .number = base + 109},
    {.entity = ^^src::Arena, .number = base + 110},
    {.entity = ^^src::Singleton, .number = base + 111},
    {.entity = ^^src::Recorded, .number = base + 112},
    {.entity = ^^src::Replayed, .number = base + 113},
    {.entity = ^^src::Durable, .number = base + 114},
    {.entity = ^^src::Computed, .number = base + 115},
    {.entity = ^^src::Vendor, .number = base + 116},
    {.entity = ^^src::Calibrated, .number = base + 117},
    {.entity = ^^src::Hlc, .number = base + 118},
    {.entity = ^^src::Local, .number = base + 119},
    {.entity = ^^src::Gossiped, .number = base + 120},
    {.entity = ^^src::SwimMember, .number = base + 121},
    {.entity = ^^src::HyParView, .number = base + 122},
    {.entity = ^^src::Plumtree, .number = base + 123},
    {.entity = ^^src::IntegrityVerified, .number = base + 124},
    {.entity = ^^src::JsonRegistry, .number = base + 125},
    {.entity = ^^src::NetworkRecipeRegistry, .number = base + 126},
    {.entity = ^^src::Ir001, .number = base + 127},
    {.entity = ^^src::CcAlgorithm, .number = base + 128},
    {.entity = ^^src::QdiscConfig, .number = base + 129},
    {.entity = ^^src::Ring, .number = base + 130},
    {.entity = ^^src::Vigil, .number = base + 131},
    {.entity = ^^src::Meridian, .number = base + 132},
    {.entity = ^^src::RegionOps, .number = base + 133},
    {.entity = ^^src::IncastConfig, .number = base + 134},
    {.entity = ^^src::RoceConfig, .number = base + 135},
    {.entity = ^^src::Mtls, .number = base + 136},
    {.entity = ^^src::AdmissionDecision, .number = base + 137},
    {.entity = ^^src::ConnectionPool, .number = base + 138},
    {.entity = ^^src::Pingmesh, .number = base + 139},
    {.entity = ^^src::Ptp, .number = base + 140},
    {.entity = ^^src::PathSwap, .number = base + 141},
    {.entity = ^^src::TcpInfo, .number = base + 142},
    {.entity = ^^src::KernelTelemetry, .number = base + 143},
    {.entity = ^^src::Xdp, .number = base + 144},
    {.entity = ^^src::BpfMap, .number = base + 145},
    {.entity = ^^src::GossipMulticast, .number = base + 146},
    {.entity = ^^src::TcEbpf, .number = base + 147},
    {.entity = ^^src::SdcVerified, .number = base + 148},
    {.entity = ^^src::NicConfig, .number = base + 149},
    {.entity = ^^src::SrIov, .number = base + 150},
    {.entity = ^^src::TcamTable, .number = base + 151},
    {.entity = ^^src::TcamFlowRule, .number = base + 152},
    {.entity = ^^src::ForgePhase, .number = base + 153},
    {.entity = ^^src::TransportPosture, .number = base + 154},
    {.entity = ^^src::FromUserPath, .number = base + 155},
    {.entity = ^^src::FromEnvPath, .number = base + 156},
    {.entity = ^^src::FromConfigPath, .number = base + 157},
    {.entity = ^^src::CipherPath, .number = base + 158},
    {.entity = ^^src::ArchPinned, .number = base + 159},
    {.entity = ^^trust::Verified, .number = base + 160},
    {.entity = ^^trust::Tested, .number = base + 161},
    {.entity = ^^trust::Unverified, .number = base + 162},
    {.entity = ^^trust::Assumed, .number = base + 163},
    {.entity = ^^trust::External, .number = base + 164},
    {.entity = ^^access::RW, .number = base + 165},
    {.entity = ^^access::RO, .number = base + 166},
    {.entity = ^^access::WO, .number = base + 167},
    {.entity = ^^access::W1C, .number = base + 168},
    {.entity = ^^access::W1S, .number = base + 169},
    {.entity = ^^access::WriteOnce, .number = base + 170},
    {.entity = ^^access::AppendOnly, .number = base + 171},
    {.entity = ^^access::Unique, .number = base + 172},
    {.entity = ^^access::AutoIncrement, .number = base + 173},
    {.entity = ^^access::Deprecated, .number = base + 174},
    {.entity = ^^::fixy::tags::version::V, .number = base + 175},
    {.entity = ^^::fixy::tags::vessel_trust::FromPytorch, .number = base + 176},
    {.entity = ^^policy::secret_policy_base, .number = base + 177},
    {.entity = ^^policy::AuditedLogging, .number = base + 178},
    {.entity = ^^policy::WireSerialize, .number = base + 179},
    {.entity = ^^policy::HashForCompare, .number = base + 180},
    {.entity = ^^policy::LengthOnly, .number = base + 181},
    {.entity = ^^policy::UserDisplay, .number = base + 182},
    {.entity = ^^policy::AuthorizedReplay, .number = base + 183},

    // The predicate classes of fixy/Predicates.h.
    {.entity = ^^::fixy::IsPositive, .number = base + 300},
    {.entity = ^^::fixy::IsNonNegative, .number = base + 301},
    {.entity = ^^::fixy::IsNonZero, .number = base + 302},
    {.entity = ^^::fixy::IsZero, .number = base + 303},
    {.entity = ^^::fixy::IsNonNull, .number = base + 304},
    {.entity = ^^::fixy::IsPowerOfTwo, .number = base + 305},
    {.entity = ^^::fixy::IsNonEmpty, .number = base + 306},
    {.entity = ^^::fixy::Aligned, .number = base + 307},
    {.entity = ^^::fixy::InRange, .number = base + 308},
    {.entity = ^^::fixy::BoundedAbove, .number = base + 309},
    {.entity = ^^::fixy::LengthGe, .number = base + 310},
    {.entity = ^^::fixy::ExactSize, .number = base + 311},
    {.entity = ^^::fixy::BoundedBelow, .number = base + 312},
    {.entity = ^^::fixy::DivisibleBy, .number = base + 313},
    {.entity = ^^::fixy::refined_algebra::AllOf, .number = base + 314},
    {.entity = ^^::fixy::refined_algebra::AnyOf, .number = base + 315},
    {.entity = ^^::fixy::refined_algebra::Negate, .number = base + 316},
    {.entity = ^^::fixy::refined_algebra::Implies, .number = base + 317},
};

}  // namespace detail::federated_numbers

// The family of a federated identity: the roster above, and the bound of the
// numbers that an annotation declares.
inline constexpr ::foundation::reflect::numbered_family federated_identity_family{
    .name = "a federated identity",
    .roster = detail::federated_numbers::roster,
    .roster_size = sizeof(detail::federated_numbers::roster) / sizeof(detail::federated_numbers::roster[0]),
    .annotation_bound = federation_number_base};

// The number of the row of the class or the class template, or zero when
// the roster lists neither.  Each number of the roster is at or above the
// base, so no row has the number zero.  Complexity: linear in the rows.
[[nodiscard]] consteval std::uint64_t federated_number_of(std::meta::info entity) {
    for (const ::foundation::reflect::numbered_entry& row : detail::federated_numbers::roster) {
        if (row.entity == entity) return row.number;
    }
    return 0;
}

// True when each row holds a number at or above the base, and no two rows
// share a number or an entity.  Complexity: quadratic in the rows.
[[nodiscard]] consteval bool is_federated_roster_distinct() {
    const auto& rows = detail::federated_numbers::roster;
    const std::size_t count = federated_identity_family.roster_size;
    for (std::size_t place = 0; place < count; ++place) {
        if (rows[place].number < federation_number_base) return false;
        for (std::size_t other = place + 1; other < count; ++other) {
            if (rows[other].number == rows[place].number || rows[other].entity == rows[place].entity) return false;
        }
    }
    return true;
}

namespace detail::federated_form {

// The template arguments of a specialization that the walk builds, one at a
// time.
template <std::meta::info... Arguments>
struct argument_pack {};

template <class Pack, std::meta::info Next>
struct appended;

template <std::meta::info... Arguments, std::meta::info Next>
struct appended<argument_pack<Arguments...>, Next> {
    using type = argument_pack<Arguments..., Next>;
};

template <class Pack, std::meta::info Next>
using appended_t = typename appended<Pack, Next>::type;

// The specialization of the template with the arguments of the pack.  The
// walk asks for it only with one argument or more.
template <std::meta::info Template, class Pack>
struct substituted;

template <std::meta::info Template, std::meta::info... Arguments>
struct substituted<Template, argument_pack<Arguments...>> {
    [[nodiscard]] static consteval std::meta::info make() {
        std::meta::info const arguments[] = {Arguments...};
        return std::meta::substitute(Template, arguments);
    }
    static constexpr std::meta::info value = make();
};

template <std::meta::info Template, class Pack>
inline constexpr std::meta::info substituted_v = substituted<Template, Pack>::value;

template <class Element, std::size_t Extent>
using extent_array_t = Element[Extent];

[[nodiscard]] consteval std::meta::info form_of(std::meta::info type);

// The pack with one more argument after its last.
[[nodiscard]] consteval std::meta::info with_argument(std::meta::info pack, std::meta::info argument) {
    return std::meta::dealias(std::meta::substitute(^^appended_t, {pack, std::meta::reflect_constant(argument)}));
}

// The federated form of a template argument: of a type, its form, and of a
// value or a template, the argument itself.
[[nodiscard]] consteval std::meta::info form_of_argument(std::meta::info argument) {
    return std::meta::is_type(argument) ? form_of(argument) : argument;
}

// The specialization with each argument in its form, and with the tags of a
// PermSet in the order of their numbered ids.  Two tags with one numbered
// id keep the order of their places, and they give one image in either
// order.  Complexity: linear in the arguments, and quadratic for the tags of
// a PermSet.
[[nodiscard]] consteval std::meta::info form_of_specialization(std::meta::info type) {
    const std::meta::info family = std::meta::template_of(type);
    if (family == ^^::foundation::effects::Row) return ::foundation::effects::canonical_row_of(type);
    const ::foundation::reflect::ReflectionList arguments = ::foundation::reflect::template_arguments_list(type);
    const std::size_t count = arguments.size();
    std::meta::info pack = ^^argument_pack<>;
    bool is_changed = false;
    if (family == ^^::foundation::permissions::PermSet) {
        std::uint64_t last_id = 0;
        std::size_t last_place = count;
        for (std::size_t slot = 0; slot < count; ++slot) {
            std::size_t chosen = count;
            std::uint64_t chosen_id = 0;
            for (std::size_t place = 0; place < count; ++place) {
                const std::uint64_t id =
                    ::foundation::reflect::numbered_id(form_of(arguments[place]), federated_identity_family);
                const bool is_after_last = last_place == count || id > last_id || (id == last_id && place > last_place);
                const bool is_before_chosen = chosen == count || id < chosen_id || (id == chosen_id && place < chosen);
                if (is_after_last && is_before_chosen) {
                    chosen = place;
                    chosen_id = id;
                }
            }
            const std::meta::info formed = form_of(arguments[chosen]);
            is_changed = is_changed || chosen != slot || formed != arguments[chosen];
            pack = with_argument(pack, formed);
            last_id = chosen_id;
            last_place = chosen;
        }
    } else {
        for (const std::meta::info argument : arguments) {
            const std::meta::info formed = form_of_argument(argument);
            is_changed = is_changed || formed != argument;
            pack = with_argument(pack, formed);
        }
    }
    if (!is_changed) return type;
    return std::meta::extract<std::meta::info>(
        std::meta::substitute(^^substituted_v, {std::meta::reflect_constant(family), pack}));
}

// The federated form of a type: the type with each effect row and each
// PermSet inside it in its canonical form.  A qualifier, a pointer, a
// reference and an array keep their place.  Complexity: linear in the nodes
// of the tree of template arguments.
[[nodiscard]] consteval std::meta::info form_of(std::meta::info type) {
    type = std::meta::dealias(type);
    if (std::meta::is_const_type(type)) return std::meta::add_const(form_of(std::meta::remove_const(type)));
    if (std::meta::is_volatile_type(type)) return std::meta::add_volatile(form_of(std::meta::remove_volatile(type)));
    if (std::meta::is_lvalue_reference_type(type)) {
        return std::meta::add_lvalue_reference(form_of(std::meta::remove_reference(type)));
    }
    if (std::meta::is_rvalue_reference_type(type)) {
        return std::meta::add_rvalue_reference(form_of(std::meta::remove_reference(type)));
    }
    if (std::meta::is_pointer_type(type)) return std::meta::add_pointer(form_of(std::meta::remove_pointer(type)));
    if (std::meta::is_array_type(type)) {
        const std::meta::info element = std::meta::remove_extent(type);
        const std::meta::info formed = form_of(element);
        if (formed == element) return type;
        return std::meta::dealias(
            std::meta::substitute(^^extent_array_t, {formed, std::meta::reflect_constant(std::meta::extent(type))}));
    }
    if ((std::meta::is_class_type(type) || std::meta::is_enum_type(type)) && std::meta::has_template_arguments(type)) {
        return form_of_specialization(type);
    }
    return type;
}

}  // namespace detail::federated_form

// The federated form of the type: the type with each effect row in its
// canonical form and with the tags of each PermSet in the order of their
// numbered ids.
[[nodiscard]] consteval std::meta::info federated_form_of(std::meta::info type) {
    return detail::federated_form::form_of(type);
}

// The federated row hash of T: the numbered id of the federated form of T in
// the federated family.  It reads numbers and no name, so two builds, two
// toolchains and a rename give one hash.  A class of T with no number stops
// the build, and the refusal names it.
template <class T>
[[nodiscard]] consteval std::uint64_t federated_row_hash() {
    return ::foundation::reflect::numbered_id(federated_form_of(^^T), federated_identity_family);
}

template <class T>
inline constexpr std::uint64_t federated_row_hash_v = federated_row_hash<T>();

// The key of T for peers that can run another toolchain: the toolchain tag
// of foundation/diag/RowHash.h, then the federated row hash of T.  The hash
// reads no name, so the names need no guard of a toolchain.  The tag stays
// for the body of the entry: it is code that one compiler made, and the body
// of another compiler need not run here.  So two toolchains take two slots,
// and a miss between them is safe where a hit is not.
template <class T>
[[nodiscard]] consteval std::uint64_t federation_key_with_toolchain() {
    return ::foundation::reflect::combine_ids(::foundation::diag::federation_toolchain_tag(), federated_row_hash<T>());
}

template <class T>
inline constexpr std::uint64_t federation_key_with_toolchain_v = federation_key_with_toolchain<T>();

}  // namespace fixy::federation
