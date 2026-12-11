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
// The blocks:
//   base + 1 to 99      the effect row and the canonical wrappers, with the
//                       parts that their aliases name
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
#include <foundation/effects/Computation.h>
#include <foundation/effects/Row.h>
#include <foundation/reflect/NumberedId.h>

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

}  // namespace fixy::federation
