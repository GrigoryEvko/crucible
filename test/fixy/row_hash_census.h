// The carrier census of the row hash.  test_row_hash_wrappers.cpp
// includes this header for its checks.  The fixture
// neg_row_hash_census_undisposed_carrier declares a class with no row, and
// then it includes this header.  The fixture then compiles only the census,
// and not the other checks of the test.

#pragma once

#include <fixy/Aliases.h>
#include <fixy/Atom.h>
#include <fixy/atoms/Barrier.h>
#include <fixy/atoms/Ctrl.h>
#include <fixy/atoms/Dispatch.h>
#include <fixy/atoms/Fp.h>
#include <fixy/atoms/Global.h>
#include <fixy/atoms/Hw.h>
#include <fixy/atoms/Observe.h>
#include <fixy/atoms/Os.h>
#include <fixy/atoms/Regime.h>
#include <fixy/atoms/Scope.h>
#include <fixy/atoms/Simd.h>
#include <fixy/atoms/Stack.h>
#include <fixy/atoms/Stdio.h>
#include <fixy/atoms/Sync.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/Axis.h>
#include <fixy/Bands.h>
#include <fixy/Budgeted.h>
#include <fixy/CanonicalOrder.h>
#include <fixy/channels/Endpoint.h>
#include <fixy/channels/LazyEstablishedChannel.h>
#include <fixy/channels/StageEndpointBridge.h>
#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/channels/SwmrSession.h>
#include <fixy/Collision.h>
#include <fixy/concurrent/AtomicSnapshot.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/BroadcastRing.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <fixy/concurrent/ChunkRing.h>
#include <fixy/concurrent/ChaseLevDeque.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/HandleTraits.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/MergeRing.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <fixy/concurrent/MpmcRing.h>
#include <fixy/concurrent/MpscRing.h>
#include <fixy/concurrent/PayloadRow.h>
#include <fixy/concurrent/PermissionFork.h>
#include <fixy/concurrent/PermissionedBoxChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/Phaser.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/concurrent/RingValue.h>
#include <fixy/concurrent/Spawn.h>
#include <fixy/concurrent/SpscEnds.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/concurrent/StreamRing.h>
#include <fixy/concurrent/Stage.h>
#include <fixy/concurrent/StageShape.h>
#include <fixy/concurrent/TurnWire.h>
#include <fixy/concurrent/WireRing.h>
#include <fixy/concurrent/WireRow.h>
#include <fixy/os/Topology.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkingSet.h>
#include <fixy/Corpus.h>
#include <fixy/Ctx.h>
#include <fixy/CyclicBuffer.h>
#include <foundation/core/Cyclic.h>
#include <foundation/core/MarkedAddress.h>
#include <foundation/core/PowerOfTwo.h>
#include <foundation/core/Stamp.h>
#include <foundation/core/Budget.h>
#include <foundation/core/FlagBits.h>
#include <fixy/Elementwise.h>
#include <fixy/Reductions.h>
#include <fixy/EpochArena.h>
#include <fixy/EpochVersioned.h>
#include <fixy/Fn.h>
#include <fixy/fp/Canonicalize.h>
#include <fixy/fp/Polynomial.h>
#include <fixy/GradedFacade.h>
#include <fixy/handle/Once.h>
#include <fixy/handle/ProofCell.h>
#include <fixy/handle/PublishOnce.h>
#include <fixy/handle/Published.h>
#include <fixy/Insights.h>
#include <fixy/Machine.h>
#include <fixy/Mutation.h>
#include <fixy/os/Cgroup.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Io.h>
#include <fixy/os/Loader.h>
#include <fixy/os/Mmap.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Sched.h>
#include <fixy/os/SchedClass.h>
#include <fixy/os/Socket.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/SpinLock.h>
#include <fixy/os/ThreadName.h>
#include <fixy/os/Time.h>
#include <fixy/os/OwnedMmap.h>
#include <fixy/OwnedRegion.h>
#include <fixy/os/Path.h>
#include <fixy/Qtt.h>
#include <fixy/Refined.h>
#include <fixy/Reject.h>
#include <fixy/Role.h>
#include <fixy/Saturate.h>
#include <foundation/core/Saturated.h>
#include <fixy/ScopedView.h>
#include <fixy/Secret.h>
#include <fixy/session/ChannelMessage.h>
#include <fixy/session/Checkpoint.h>
#include <fixy/session/ContentAddressed.h>
#include <fixy/session/Delegate.h>
#include <fixy/session/Do.h>
#include <fixy/session/Handle.h>
#include <fixy/session/MachineBridge.h>
#include <fixy/session/Projection.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/ProtocolChannel.h>
#include <fixy/session/Replay.h>
#include <fixy/session/Stepping.h>
#include <fixy/session/Turns.h>
#include <fixy/session/VigilMode.h>
#include <fixy/session/Witnessed.h>
#include <fixy/SharedRegion.h>
#include <fixy/Stale.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <fixy/Throws.h>
#include <foundation/AlignedBytes.h>
#include <foundation/algebra/Graded.h>
#include <foundation/algebra/GradedTrait.h>
#include <foundation/algebra/Lattice.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/algebra/lattices/AllocClassLattice.h>
#include <foundation/algebra/lattices/BarrierStrengthLattice.h>
#include <foundation/algebra/lattices/BoolLattice.h>
#include <foundation/algebra/lattices/ChainLattice.h>
#include <foundation/algebra/lattices/CipherTierLattice.h>
#include <foundation/algebra/lattices/ClockSourceLattice.h>
#include <foundation/algebra/lattices/ConfLattice.h>
#include <foundation/algebra/lattices/DetSafeLattice.h>
#include <foundation/algebra/lattices/DualLattice.h>
#include <foundation/algebra/lattices/EnumValuePins.h>
#include <foundation/algebra/lattices/FractionalLattice.h>
#include <foundation/algebra/lattices/HappensBefore.h>
#include <foundation/algebra/lattices/HotPathLattice.h>
#include <foundation/algebra/lattices/DurabilityLattice.h>
#include <foundation/algebra/lattices/MemoryScopeLattice.h>
#include <foundation/algebra/lattices/MonotoneLattice.h>
#include <foundation/algebra/lattices/PinningRequirementLattice.h>
#include <foundation/algebra/lattices/ProductLattice.h>
#include <foundation/algebra/lattices/QttSemiring.h>
#include <foundation/algebra/lattices/RecipeFamilyLattice.h>
#include <foundation/algebra/lattices/ResidencyHeatLattice.h>
#include <foundation/algebra/lattices/SchedulerPolicyLattice.h>
#include <foundation/algebra/lattices/SeqPrefixLattice.h>
#include <foundation/algebra/lattices/StalenessSemiring.h>
#include <foundation/algebra/lattices/StrongCounterLattice.h>
#include <foundation/algebra/lattices/SuspendBehaviorLattice.h>
#include <foundation/algebra/lattices/ToleranceLattice.h>
#include <foundation/algebra/lattices/TrustLattice.h>
#include <foundation/algebra/lattices/VendorLattice.h>
#include <foundation/algebra/lattices/WaitLattice.h>
#include <foundation/algebra/Modality.h>
#include <foundation/Brand.h>
#include <foundation/contracts/Armed.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/ArenaFrame.h>
#include <foundation/core/ByteFacts.h>
#include <foundation/core/ByteMarks.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/CyclicCursor.h>
#include <foundation/core/Domain.h>
#include <foundation/core/ForeignBlock.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/KeptWord.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/OwnerParts.h>
#include <foundation/core/Seat.h>
#include <foundation/core/SharedArena.h>
#include <foundation/diag/Catalog.h>
#include <foundation/diag/FailClosed.h>
#include <foundation/diag/Insights.h>
#include <foundation/diag/JsonEmitter.h>
#include <foundation/diag/RowHash.h>
#include <foundation/diag/RowMismatch.h>
#include <foundation/diag/Runtime.h>
#include <foundation/diag/Tag.h>
#include <foundation/diag/tags/Aborts.h>
#include <foundation/diag/tags/Rows.h>
#include <foundation/diag/tags/Tiers.h>
#include <foundation/diag/tags/Wrappers.h>
#include <foundation/effects/Capability.h>
#include <foundation/effects/Computation.h>
#include <foundation/effects/Concurrent.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Lift.h>
#include <foundation/effects/Resources.h>
#include <foundation/effects/Row.h>
#include <foundation/effects/ThreadClaim.h>
#include <foundation/IdBatch.h>
#include <foundation/Locked.h>
#include <foundation/NoObject.h>
#include <foundation/permissions/Fwd.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>
#include <foundation/permissions/PermSet.h>
#include <foundation/permissions/ReadView.h>
#include <foundation/permissions/SharedPermission.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/RegionMoves.h>
#include <foundation/reflect/Enumerate.h>
#include <foundation/reflect/EnumName.h>
#include <foundation/reflect/Hash.h>
#include <foundation/reflect/Instance.h>
#include <foundation/reflect/Signature.h>
#include <foundation/Simd.h>
#include <foundation/SwissTableBuffer.h>
#include <foundation/ThreadLocalRef.h>

// The build writes this header from the tree: it includes each public
// header of include/fixy and include/foundation (test/fixy/CMakeLists.txt).
#include <census_public_headers.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <string_view>
#include <tuple>
#include <vector>

// ---------------------------------------------------------------------
// Every carrier in the tree is off the zero slot, or says why it is not.
//
// Zero is what the primary template answers for a type that carries no
// row, and it is also the value the live kernel-cache lookup passes as
// its row.  So a carrier that folds to zero does not merely share a slot
// with another carrier.  It shares the most-used slot in the cache with
// every bare payload in the tree, and the probe that finds it returns on
// row equality with no second check.  Before this census, some sixty
// carriers sat there: session handles, permissions, stages, pipelines,
// contexts, capabilities, and the mutation carriers beside the two that
// happened to be graded.
//
// The roster is reflected out of the namespaces that hold carriers, so a
// carrier added to one of them is in the census the moment it is
// declared.  Every roster member needs exactly one disposition: a
// witness instance whose row hash is not zero, or a stated reason why no
// row belongs to it.  There is no third outcome.  A member with no
// disposition, with two, or with a witness that folds to zero counts as
// unproven, and the proven count then falls short of the roster.  An
// entry that names nothing in the roster is stale, and a stale table is
// how this census would rot, so it reddens too.
//
// The namespace list is held to the same rule one level up.  Every
// namespace under fixy and foundation that declares a class is either
// censused or named as vocabulary with a reason.  A new namespace is
// therefore a red build until someone decides which it is.
//
// The census sees what this translation unit includes.  The include list
// above names the headers whose types the cells below name.  The build
// also writes census_public_headers.h from the tree, and that header
// includes each public header of both layers.  A hand-kept list can miss
// a header, and the census then never sees a decorator, a door or a query
// that it declares.  With the list from the tree, a header that a later
// commit adds joins the census at once, and a
// carrier in it with no disposition fails the census
// (neg_row_hash_census_undisposed_carrier).
//
// The census stands outside the unnamed namespace, because its witness
// tags reach a row hash, and a stable id refuses a type with internal
// linkage.

namespace census {

namespace fa = ::foundation::algebra;
namespace fe = ::foundation::effects;
namespace fp = ::foundation::permissions;

struct CarrierWitness {
    std::meta::info const entity;
    std::meta::info const witness;
};

struct StatedZero {
    std::meta::info const entity;
    std::string_view const reason;
};

struct Verdict {
    std::size_t roster = 0;
    std::size_t proven = 0;
    std::size_t stale = 0;
};

[[nodiscard]] consteval bool is_roster_member(std::meta::info member) {
    if (std::meta::is_class_template(member)) return true;
    return std::meta::is_type(member) && !std::meta::is_type_alias(member) && std::meta::is_class_type(member)
        && std::meta::has_identifier(member);
}

// A witness must be an instance of the member it stands for, so that a
// table row cannot prove one carrier with the hash of another.
[[nodiscard]] consteval bool witness_stands_for(std::meta::info witness, std::meta::info entity) {
    std::meta::info const dealiased = std::meta::dealias(witness);
    if (std::meta::is_class_template(entity)) {
        return std::meta::has_template_arguments(dealiased) && std::meta::template_of(dealiased) == entity;
    }
    return dealiased == entity;
}

// The row hash of each witness, in table order.  It is the one step that
// needs a splice, so it is the one step that is an expansion.
template <auto const& Carriers>
[[nodiscard]] consteval auto witness_hashes() {
    std::array<std::uint64_t, std::size(Carriers)> hashes{};
    std::size_t index = 0;
    template for (constexpr CarrierWitness row : Carriers) {
        hashes[index++] = ::foundation::diag::row_hash_contribution_v<typename[:row.witness:]>;
    }
    return hashes;
}

// The position of `entity` in the `count` entities at `entities`, or
// `count` when no entity is equal.  The read goes through a pointer, because
// a read through a vector subscript or a vector iterator costs three times
// as much in a constant evaluation.  O(count).
[[nodiscard]] consteval std::size_t position_of(std::meta::info const* entities, std::size_t count,
                                                std::meta::info entity) {
    for (std::size_t index = 0; index < count; ++index)
        if (entities[index] == entity) return index;
    return count;
}

// Each table row finds its member in the roster one time.  The member then
// keeps the number of its rows and the verdict of its last row.  A member is
// proven when it has one row and that row proves it.  A row that finds no
// member is stale.  The cost is O(rows * roster) comparisons.
template <auto const& Namespaces, auto const& Carriers, auto const& Zeros>
[[nodiscard]] consteval Verdict run() {
    Verdict verdict{};
    auto const hashes = witness_hashes<Carriers>();
    std::vector<std::meta::info> roster;
    for (std::meta::info ns : Namespaces) {
        std::vector<std::meta::info> const members = std::meta::members_of(ns, std::meta::access_context::current());
        std::meta::info const* member = members.data();
        for (std::size_t index = 0; index < members.size(); ++index)
            if (is_roster_member(member[index])) roster.push_back(member[index]);
    }
    verdict.roster = roster.size();
    std::vector<std::size_t> dispositions(roster.size());
    std::vector<std::uint8_t> last_row_proves(roster.size());
    std::size_t* disposition = dispositions.data();
    std::uint8_t* proves = last_row_proves.data();
    for (std::size_t row = 0; row < std::size(Carriers); ++row) {
        std::size_t const index = position_of(roster.data(), roster.size(), Carriers[row].entity);
        if (index == roster.size()) {
            ++verdict.stale;
            continue;
        }
        ++disposition[index];
        proves[index] = hashes[row] != 0 && witness_stands_for(Carriers[row].witness, Carriers[row].entity) ? 1 : 0;
    }
    for (StatedZero const& zero : Zeros) {
        std::size_t const index = position_of(roster.data(), roster.size(), zero.entity);
        if (index == roster.size()) {
            ++verdict.stale;
            continue;
        }
        ++disposition[index];
        proves[index] = zero.reason.empty() ? 0 : 1;
    }
    for (std::size_t index = 0; index < roster.size(); ++index)
        if (disposition[index] == 1 && proves[index] == 1) ++verdict.proven;
    return verdict;
}

// ── The stand-in roster ──────────────────────────────────────────────
//
// The census is only worth its green if it can go red.  This roster is
// small enough to know the answer for: two carriers that fold, one whose
// witness folds to zero, one with no disposition at all, and one table
// row that names something outside the roster.  The verdict must count
// exactly two proven members and one stale row.

namespace standin {

struct GradedProbe {
    static constexpr fa::ModalityKind modality = fa::ModalityKind::Absolute;
    using lattice_type = fa::lattices::DetSafeLattice::At<fa::lattices::DetSafeTier::Pure>;
    using value_type = int;
};

struct discipline_identity;

struct DisciplineProbe {
    using row_discipline = discipline_identity;
    using row_payload = int;
};

template <typename T>
struct SilentCarrier {};

struct Undisposed {};

}  // namespace standin

inline constexpr std::meta::info kStandinNamespaces[] = {^^standin};

inline constexpr CarrierWitness kStandinCarriers[] = {
    {^^standin::GradedProbe, ^^standin::GradedProbe},
    {^^standin::DisciplineProbe, ^^standin::DisciplineProbe},
    {^^standin::SilentCarrier, ^^standin::SilentCarrier<int>},
    {^^::foundation::core::Bits, ^^int},
};

inline constexpr StatedZero kStandinZeros[] = {
    {^^standin::discipline_identity, "an identity, declared and never defined"},
};

inline constexpr Verdict kStandinVerdict = run<kStandinNamespaces, kStandinCarriers, kStandinZeros>();

static_assert(kStandinVerdict.roster == 5, "the stand-in roster did not reflect the five classes it declares");
static_assert(kStandinVerdict.proven == 3,
              "the census proved a member it must not.  Of five stand-in members, the graded probe, the "
              "discipline probe and the reasoned identity are proven; a carrier whose witness folds to zero "
              "and a carrier with no disposition must both stay unproven");
static_assert(kStandinVerdict.stale == 1, "the census did not count the one table row that names a type outside "
                                          "the stand-in roster");

// ── The carrier namespaces ───────────────────────────────────────────

inline constexpr std::meta::info kCensusNamespaces[] = {
    ^^::foundation,
    ^^::foundation::core,
    ^^::foundation::algebra,
    ^^::foundation::permissions,
    // The classes of the Simd facade are in its target namespace, whose name
    // follows the target (the target namespace of foundation/Platform.h).
    std::meta::parent_of(^^::foundation::simd::vec),
    // The count types of the shifts read no type of the target, so they stand
    // in foundation::simd itself.
    ^^::foundation::simd,
    ^^::foundation::effects,
    ^^::foundation::effects::resource,
    ^^::fixy,
    ^^::fixy::session,
    ^^::fixy::session::vigil_mode,
    ^^::fixy::session::witness,
    ^^::fixy::concurrent,
    ^^::fixy::channels,
    ^^::fixy::channels::swmr_session,
    ^^::fixy::handle,
    ^^::fixy::io,
    ^^::fixy::fs,
    ^^::fixy::os,
    ^^::fixy::mmap,
    ^^::fixy::pages,
    ^^::fixy::numa,
    ^^::fixy::net,
    ^^::fixy::perf,
    ^^::fixy::bpf,
    ^^::fixy::fp,
    ^^::fixy::sched,
    ^^::fixy::spin,
    ^^::fixy::time,
    ^^::fixy::topology,
    ^^::fixy::observe,
};

// Namespaces that declare classes and hold no carrier.  Each holds the
// vocabulary a grade is spelled in, or the machinery that reads grades,
// and none of their types is a value that crosses a kernel signature.
struct StatedVocabulary {
    std::meta::info const ns;
    std::string_view const reason;
};

inline constexpr std::string_view kGradeVocabulary =
    "grade vocabulary: the atoms, poles, tags and lattice points a grade is spelled in, never a value";
inline constexpr std::string_view kMachinery =
    "machinery that computes over grades at compile time; nothing here is a value in a signature";

inline constexpr StatedVocabulary kVocabularyNamespaces[] = {
    {^^::foundation::core::unit, "the units and the dimensions of a Quantity: tags that a type names at compile "
                                 "time, and none of them is a value"},
    {^^::foundation::core::side, "the roles of the arguments of a call: empty tags that a Side names at compile "
                                 "time, and none of them is a value"},
    {^^::fixy::sat, "the grant tag of the key of the saturating doors: an empty tag that a grant names at compile "
                    "time, and it is never a value"},
    {^^::fixy::concurrent::spsc_ends_witness,
     "the owner and the brand that the witness rows of the split of an SPSC owner name: no code builds one, and they "
     "are no carriers"},
    {^^::foundation::core::class_family_witness,
     "the base and the tag that the witness row of the role of a class family names: no code builds one, and they "
     "are no carriers"},
    {^^::fixy::concurrent::drain_claim_witness,
     "the tag and the brand that the witness row of the drain claim of a channel names: no code builds a channel of "
     "them, and they are no carriers"},
    {^^::fixy::channels::swmr_session::frame_witness,
     "the tags and the brands that the witness rows of the handles of a frame of a session name: no code builds a "
     "session of them, and they are no carriers"},
    {^^::fixy::channels::endpoint_witness,
     "the tags and the context that the witness row of an endpoint names: no code builds a channel of them, and they "
     "are no carriers"},
    // The element ops are in the target namespace of their header, whose name
    // follows the target (the target namespace of foundation/Platform.h).
    {std::meta::parent_of(^^::foundation::core::elementwise::Sum),
     "the ops of one element of the pointwise walk: empty classes that a walk calls, and none of them is a value "
     "in a kernel signature"},
    {^^::foundation::os, "the raw system call primitive, its argument words, the kernel floor, the owner of a "
                         "guarded map and the reservations of the page source: words and memory of the kernel "
                         "interface that carry no grade"},
    {^^::foundation::os::side, "the role of the offset of a range of the page source: an empty tag that a Side "
                               "names at compile time, and no value"},
    {^^::foundation::os::elf, "the records of the ELF format, the ids of its tables and the checked image of its "
                              "bytes: words of a format of the ABI that carry no grade"},
    {^^::fixy::btf, "the records of the BPF Type Format and of its section .BTF.ext, the ids of its types, the type "
                    "records that a read owns, the field offsets of a CO-RE relocation and the difference of a "
                    "layout: words of a format of the kernel that carry no grade"},
    {^^::fixy::cgroup, "the free memory of a host and of a cgroup: counts of bytes that one reading of the files "
                       "of the kernel gave, and they carry no grade"},
    // The memory doors of a level are in the target namespace of their
    // header, whose name follows the target (foundation/os/MemoryLevel.h).
    {std::meta::parent_of(^^::foundation::os::MemoryLine),
     "the line of a store past the caches and the run that fences such stores: memory of the hardware interface "
     "that carries no grade"},
    {^^::foundation::alloc, "the layout of an allocation: a count of bytes and an alignment that the allocation door "
                            "takes, words of a request that carry no grade.  Also the epoch arenas: an arena holds "
                            "storage and makes no claim about the objects in it, an epoch lives in the frame of "
                            "with_epoch and holds a borrow of the arena, and the brand of the epochs is an empty "
                            "tag that holds nothing"},
    {^^::foundation::alloc::side, "the roles of the bases and the lengths of a window record: empty tags that a Side "
                                  "names at compile time, and no value"},
    {^^::foundation::heap, "the typed testing door of the allocator: the scope of the heap of a thread and its "
                           "blocks, which live in the body of the scope and cross no kernel signature"},
    {^^::foundation::heap::heap_tag, "the tag of the permission of the owner of a heap: an empty class that a "
                                     "Permission names at compile time, and no value"},
    {^^::fixy::tags::source, kGradeVocabulary},
    {^^::fixy::tags::trust, kGradeVocabulary},
    {^^::fixy::tags::access, kGradeVocabulary},
    {^^::fixy::tags::version, kGradeVocabulary},
    {^^::fixy::tags::vessel_trust, kGradeVocabulary},
    {^^::fixy::tags::secret_policy, kGradeVocabulary},
    {^^::fixy::pole, kGradeVocabulary},
    {^^::fixy::pole::pred, kGradeVocabulary},
    {^^::fixy::pole::proto, kGradeVocabulary},
    {^^::fixy::pole::stale, kGradeVocabulary},
    {^^::fixy::atom, kGradeVocabulary},
    {^^::fixy::atom::barrier, kGradeVocabulary},
    {^^::fixy::atom::ctrl, kGradeVocabulary},
    {^^::fixy::atom::dispatch, kGradeVocabulary},
    {^^::fixy::atom::fp, kGradeVocabulary},
    {^^::fixy::atom::global, kGradeVocabulary},
    {^^::fixy::atom::hw, kGradeVocabulary},
    {^^::fixy::atom::observe, kGradeVocabulary},
    {^^::fixy::atom::io, kGradeVocabulary},
    {^^::fixy::atom::fs, kGradeVocabulary},
    {^^::fixy::atom::mmap, kGradeVocabulary},
    {^^::fixy::atom::leak, kGradeVocabulary},
    {^^::fixy::atom::regime, kGradeVocabulary},
    {^^::fixy::atom::scope, kGradeVocabulary},
    {^^::fixy::atom::session, kGradeVocabulary},
    {^^::fixy::atom::simd, kGradeVocabulary},
    {^^::fixy::atom::stack, kGradeVocabulary},
    {^^::fixy::atom::stdio, kGradeVocabulary},
    {^^::fixy::atom::stdio::streams, kGradeVocabulary},
    {^^::fixy::atom::sync, kGradeVocabulary},
    {^^::fixy::atom::syscall, kGradeVocabulary},
    {^^::fixy::atom::spawn, kGradeVocabulary},
    {^^::fixy::io::engine, kGradeVocabulary},
    {^^::fixy::io::zerocopy, kGradeVocabulary},
    {^^::fixy::io::ring_flag, kGradeVocabulary},
    {^^::fixy::io::side, "the roles of the two ends and the two offsets of a transfer: empty tags that a Side names "
                         "at compile time, and none of them is a value"},
    {^^::fixy::fs::open_mode, kGradeVocabulary},
    {^^::fixy::fs::flag, kGradeVocabulary},
    {^^::fixy::fs::sync_op, kGradeVocabulary},
    {^^::fixy::fs::atomicity, kGradeVocabulary},
    {^^::fixy::fs::durable_state, kGradeVocabulary},
    {^^::fixy::net::socket_kind, kGradeVocabulary},
    {^^::fixy::mmap::prot, kGradeVocabulary},
    {^^::fixy::mmap::share, kGradeVocabulary},
    {^^::fixy::mmap::advice, kGradeVocabulary},
    {^^::fixy::concurrent::channel_tag, kGradeVocabulary},
    {^^::fixy::spawn, "the holder of the parallel-for fan-out: static members only, and no object of it exists"},
    {^^::fixy::thread, "the options and the name of a thread that the thread door starts, and the block of a thread "
                       "that sleeps for a test: settings and an address of the doors, which carry no claim to fold"},
    {^^::fixy::snapshot, "the range and the snapshot of the pages that a test puts back, and the refusal of the mint: "
                         "memory of the process and words of the kernel interface that carry no claim to fold"},
    {^^::fixy::counter, "the trap of a test on a read of the counter of the core: process state of the door, which "
                        "carries no claim to fold"},
    {^^::fixy::futex, "the word, the deadline and the ends of a wait of the futex door: words of the kernel interface "
                      "that carry no claim to fold"},
    {^^::fixy::membarrier, "the proof of the registration of the process for the expedited barrier and the door of "
                           "its mint: process state of the membarrier door, which carries no claim to fold"},
    {^^::fixy::signal, "the alternate signal stack of a thread that the signal door sets: process state of the door, "
                       "which carries no claim to fold"},
    {^^::fixy::process, "the ids of a process and of a thread, and the child of a test with the report of its end: "
                        "words of the kernel interface that carry no claim to fold"},
    {^^::fixy::check, "the test language: the source of the inputs of a property and its runner, which only a test "
                      "holds, and which carry no claim to fold"},
    {^^::fixy::os::kind, "the kinds of a handle: empty tags that a Handle names at compile time, and none of them "
                         "is a value"},
    {^^::fixy::sanitize::path_traversal, kGradeVocabulary},
    {^^::fixy::session::check, "abandonment policies, a property of the build and not of the claim"},
    {^^::fixy::session::side, "the roles of the two tiers of a persistence event: empty tags that a Side names at "
                              "compile time, and none of them is a value"},
    {^^::fixy::session::detach_reason, kGradeVocabulary},
    {^^::fixy::session::position, "protocol positions that a view names; a view carries no claim to fold"},
    {^^::fixy::session::watch, "the runtime watch over live sessions: its records are process state, not a claim"},
    {^^::fixy::session::global, "global types, their labels and their reductions: the projection reads them at "
                                "compile time, and none of them is a value in a signature"},
    {^^::fixy::session::config, "configurations of the reduction semantics: a model of a running system that the "
                                "compiler reduces, and never a value in a signature"},
    {^^::fixy::session::projection_failure, "the reasons that a projection refuses, as types that a diagnostic names"},
    {^^::fixy::session::transition, "the protocol algebra: registrations, graph nodes and verdicts computed "
                                    "at compile time; nothing here is a value in a signature"},
    {^^::fixy::refined, kMachinery},
    {^^::fixy::refined_algebra, "refinement predicate combinators, which are grade vocabulary"},
    {^^::fixy::collision, kMachinery},
    {^^::fixy::corpus, kMachinery},
    {^^::fixy::canonical_order, kMachinery},
    {^^::fixy::canonical_order::layer, "the names of the layers of the canonical wrapper order: a position is read "
                                       "from each name at compile time, and none of them is a value"},
    {^^::fixy::federation, "the words, the handshake and the replay window of the federation door, and the tag of "
                           "the local cipher: runtime values and a tag that carry no grade; the peer token that the "
                           "door admits is the carrier, and it folds"},
    {^^::fixy::federation::policy, "the lists of organizations that a deployment admits, read at compile time"},
    {^^::fixy::row_discipline, "discipline identities, declared and never defined; they name claims"},
    {^^::foundation::core::row_discipline, "discipline identities, declared and never defined; they name claims"},
    {^^::fixy::refined::row_discipline, "discipline identities, declared and never defined; they name claims"},
    {^^::foundation::algebra::modality, kGradeVocabulary},
    {^^::foundation::algebra::lattices, kGradeVocabulary},
    {^^::foundation::algebra::lattices::counter_tags, kGradeVocabulary},
    {^^::foundation::algebra::net, "interaction nets, rule tables and their verdicts, which the compiler checks.  "
                                   "None of them is a value in a signature"},
    {^^::foundation::effects::ctx_cap, kGradeVocabulary},
    {^^::foundation::effects::host, "the owners a context is minted for, never passed as values"},
    {^^::foundation::effects::testing, "the test context's witness, never passed as a value"},
    {^^::foundation::effects::row_discipline, "discipline identities, declared and never defined"},
    {^^::foundation::permissions::tag, kGradeVocabulary},
    {^^::foundation::permissions::row_discipline, "discipline identities, declared and never defined"},
    {^^::foundation::brand, "brands, which are identities of instances and never fold"},
    {^^::foundation::decide, "the interval that the precondition predicates read: a pair of bounds that carries no "
                             "claim to fold"},
    {^^::foundation::diag, "the row-hash fold and the diagnostic surface themselves"},
    {^^::foundation::diag::row_discipline, "discipline identities, declared and never defined"},
    {^^::foundation::diag::side, "the roles of the two texts of a violation: empty tags that a Side names at compile "
                                 "time, and none of them is a value"},
    {^^::foundation::fail_closed, kMachinery},
    {^^::foundation::contracts, "armed cells and the roster verdict, which are gate machinery"},
    {^^::foundation::lifetime, "the annotation that refuses a lifetime start over bytes, read at compile time"},
    {^^::foundation::linear, "the annotations of the linear marker and its doors, read at compile time"},
    {^^::foundation::transfer, "the annotations of the two transfer properties and the names of the two properties, "
                               "read at compile time"},
    {^^::foundation::closure, "the facts of a callable class, the policy of a door and the verdict of the check, "
                              "read at compile time"},
    {^^::foundation::reflect, kMachinery},
};

[[nodiscard]] consteval bool is_skipped_namespace(std::meta::info ns) {
    if (!std::meta::has_identifier(ns)) return true;
    std::string_view const name = std::meta::identifier_of(ns);
    return name == "detail" || name.ends_with("_self_test") || name.ends_with("_test");
}

// Add `ns` to `out` when it declares a class, and then each namespace
// below it that does, in pre-order.  The walk reads the members of each
// namespace one time.  The cost is O(members) over the walked namespaces.
consteval void collect_namespaces(std::meta::info ns, std::vector<std::meta::info>& out) {
    std::vector<std::meta::info> const members = std::meta::members_of(ns, std::meta::access_context::current());
    std::meta::info const* member = members.data();
    bool declares_a_class = false;
    std::vector<std::meta::info> children;
    for (std::size_t index = 0; index < members.size(); ++index) {
        if (is_roster_member(member[index])) {
            declares_a_class = true;
            continue;
        }
        if (!std::meta::is_namespace(member[index]) || std::meta::is_namespace_alias(member[index])) continue;
        if (!is_skipped_namespace(member[index])) children.push_back(member[index]);
    }
    if (declares_a_class) out.push_back(ns);
    std::meta::info const* child = children.data();
    for (std::size_t index = 0; index < children.size(); ++index)
        collect_namespaces(child[index], out);
}

struct NamespaceVerdict {
    std::size_t declaring = 0;
    std::size_t disposed = 0;
    std::size_t stale = 0;
};

// Each table row finds its namespace in the declaring list one time, as
// the carrier census does.  A namespace is disposed when it has one row.
// A vocabulary row with no reason gives no disposition.  A row that finds
// no declaring namespace is stale.
[[nodiscard]] consteval NamespaceVerdict namespace_verdict() {
    std::vector<std::meta::info> declaring;
    for (std::meta::info root : {^^::foundation, ^^::fixy})
        collect_namespaces(root, declaring);
    NamespaceVerdict verdict{};
    verdict.declaring = declaring.size();
    std::vector<std::size_t> dispositions(declaring.size());
    std::size_t* disposition = dispositions.data();
    for (std::meta::info censused : kCensusNamespaces) {
        std::size_t const index = position_of(declaring.data(), declaring.size(), censused);
        if (index == declaring.size()) {
            ++verdict.stale;
            continue;
        }
        ++disposition[index];
    }
    for (StatedVocabulary const& vocabulary : kVocabularyNamespaces) {
        std::size_t const index = position_of(declaring.data(), declaring.size(), vocabulary.ns);
        if (index == declaring.size()) {
            ++verdict.stale;
            continue;
        }
        if (!vocabulary.reason.empty()) ++disposition[index];
    }
    for (std::size_t index = 0; index < declaring.size(); ++index)
        if (disposition[index] == 1) ++verdict.disposed;
    return verdict;
}

inline constexpr NamespaceVerdict kNamespaceVerdict = namespace_verdict();

static_assert(kNamespaceVerdict.declaring > 0, "no namespace under fixy or foundation declares a class, so the "
                                               "namespace census proves nothing");
static_assert(kNamespaceVerdict.disposed == kNamespaceVerdict.declaring,
              "a namespace under fixy or foundation declares a class and is neither censused nor named as "
              "vocabulary, or is named twice.  Add it to kCensusNamespaces if it holds carriers, or to "
              "kVocabularyNamespaces with the reason it holds none.");
static_assert(kNamespaceVerdict.stale == 0, "a namespace listed in the census tables no longer declares a class, "
                                            "or no longer exists.  Remove the stale row.");

// ── Witnesses ────────────────────────────────────────────────────────

struct PureRegionTag {
    using permission_row = fe::Row<>;
};

struct IoRegionTag {
    using permission_row = fe::Row<fe::Effect::IO>;
};

struct SplitSiteName {};

struct MachineState {};

struct SelfRole {};

struct PeerRole {};

struct LazyChannelWire : ::foundation::Pinned<LazyChannelWire> {};

// The owner of the object of a branded slot.
struct PublishedOwner {};

// The tags and the two brands of the single-writer many-reader witness.
struct SwmrWriterTag {
    using permission_row = ::foundation::effects::Row<>;
};
struct SwmrReaderTag {
    using permission_row = ::foundation::effects::Row<>;
};
struct SwmrReaderBrand {};
struct SwmrWriterBrand {};
// The tags and the brand of the witnesses of the three forms of the ring
// channel.  A channel names its form, its tag and the brand of its root, and
// the lanes form names the count of its lanes.
struct SpscWitnessTag {};
struct PoolWitnessTag {};
struct LanesWitnessTag {};
struct ChannelWitnessBrand {};
using SpscWitness = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::wire, int, 8,
                                                            SpscWitnessTag, ChannelWitnessBrand>;
using PoolWitness = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::pool, int, 8,
                                                            PoolWitnessTag, ChannelWitnessBrand>;
using LanesWitness =
    ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::lanes, int, 8, LanesWitnessTag,
                                            ChannelWitnessBrand, ::fixy::concurrent::LaneCount{2}>;
struct SpscBoxWitnessTag {};
using SpscBoxWitness = ::fixy::concurrent::PermissionedBoxChannel<::fixy::concurrent::ChannelForm::wire, int, 8,
                                                                  SpscBoxWitnessTag, ChannelWitnessBrand>;
struct PureRegionBrand {};
// The owner and the role of the one writer of the snapshot witness.  No code
// makes its proof.
class SnapshotWitnessOwner;
struct SnapshotWitnessRole {};
using SnapshotWitness =
    ::fixy::concurrent::AtomicSnapshot<int, ::foundation::SoleWriterProof<SnapshotWitnessOwner, SnapshotWitnessRole>>;
using SwmrWitness =
    ::fixy::channels::swmr_session::SwmrSession<int, SwmrWriterTag, SwmrReaderTag, SwmrReaderBrand, SwmrWriterBrand>;
// The handles of a frame on a named scope brand.  A frame door gives its body
// a handle on the scope brand of its call, and no code names that brand, so
// the witnesses name a brand of their own.
struct FrameScopeBrand {};
using BroadcastWitness = ::fixy::concurrent::BroadcastChannel<int, ::fixy::concurrent::LaneCells{8},
                                                              ::fixy::concurrent::LaneCount{2}, FrameScopeBrand>;
using ChunkLoopWitness = ::fixy::concurrent::ChunkLoop<int, ::fixy::concurrent::ChunkBytes{128},
                                                       ::fixy::concurrent::MostChunks{4}, FrameScopeBrand>;
using MergeWitness = ::fixy::concurrent::MergeChannel<int, ::fixy::concurrent::LaneCells{8},
                                                      ::fixy::concurrent::LaneCount{2}, FrameScopeBrand>;
using BoxMergeWitness = ::fixy::concurrent::MergeChannel<::foundation::core::Box<int>, ::fixy::concurrent::LaneCells{8},
                                                         ::fixy::concurrent::LaneCount{2}, FrameScopeBrand>;
using ParkedMergeWitness = ::fixy::concurrent::ParkedMergeChannel<int, ::fixy::concurrent::LaneCells{8},
                                                                  ::fixy::concurrent::LaneCount{2}, FrameScopeBrand>;
using ProducerPoolWitness = ::fixy::concurrent::Late<::fixy::concurrent::MergeOf<
    int, ::fixy::concurrent::LaneCells{8}, ::fixy::concurrent::LaneCount{2}>>::channel<FrameScopeBrand>::PoolEnd;
using SpscProducerHandleWitness = ::fixy::concurrent::ProducerHandle<SpscWitness, FrameScopeBrand>;
using SpscConsumerHandleWitness = ::fixy::concurrent::ConsumerHandle<SpscWitness, FrameScopeBrand>;
using SwmrWriterHandleWitness = ::fixy::channels::swmr_session::WriterHandle<SwmrWitness, FrameScopeBrand>;
using SwmrReaderHandleWitness = ::fixy::channels::swmr_session::ReaderHandle<SwmrWitness, FrameScopeBrand>;

using PureDet = fa::lattices::DetSafeLattice::At<fa::lattices::DetSafeTier::Pure>;
using ViewInt = ::foundation::core::View<int>;

// The pin proof and the placement proof.  Each is named and never built,
// because each one comes only from its mint.
using CpuPinnedWitness =
    ::fixy::CpuPinned<::fixy::AffinityMask::single(0), ::fixy::PinningPosture::PinnedExplicit, int>;
struct NumaProbeRegion final {};
using NumaPlacementWitness = ::fixy::NumaPlacement<NumaProbeRegion, ::fixy::mmap::prot::WriteCopy, PureRegionBrand>;
using NumaPolicyWitness = ::fixy::NumaPolicyPlacement<::fixy::NumaPolicy::interleave, NumaProbeRegion,
                                                      ::fixy::mmap::prot::WriteCopy, PureRegionBrand>;

// The decorators of a session handle, each over one plain handle at End.
using PlainHandle = ::fixy::session::SessionHandle<::fixy::session::End, int>;
using CrashWatchedHandle =
    ::fixy::session::CrashWatched<PlainHandle, SelfRole, PeerRole, ::fixy::session::ReliableSet<>,
                                  fe::Ctx<fe::Bg, fe::Row<fe::Effect::Bg>>>;
using RecordedHandle = ::fixy::session::Recorded<PlainHandle>;
using RecordedCrashWatchedHandle = ::fixy::session::Recorded<CrashWatchedHandle>;
using ReplayedHandle =
    ::fixy::session::Replayed<::fixy::session::SessionHandle<::fixy::session::End, ::fixy::session::ReplayCursor<>>>;
using CheckpointAtEnd = ::fixy::session::CheckpointHandle<
    PlainHandle, ::fixy::session::End, void,
    ::fixy::session::CheckpointFrame<::fixy::session::End, ::fixy::session::End, void>>;

// The three stage shapes and the two pipeline shapes, each over the
// witness stage bodies of fixy/concurrent/Stage.h.  Naming a type builds
// no stage, so no handle and no channel is made here.
namespace stage_fakes = ::fixy::concurrent::detail::stage_witness;
using StageWitness = ::fixy::concurrent::Stage<&stage_fakes::stage_pass_through, ::fixy::HotFgCtx>;
using MpmcStageWitness = ::fixy::concurrent::MpmcStage<&stage_fakes::stage_fan_in_two, ::fixy::HotFgCtx>;
using SwmrStageWitness = ::fixy::concurrent::SwmrStage<&stage_fakes::stage_swmr_publish, ::fixy::HotFgCtx>;
using PipelineWitness = ::fixy::concurrent::Pipeline<StageWitness>;
using PipelineDagWitness = ::fixy::concurrent::PipelineDag<
    ::fixy::concurrent::StageGraph<::fixy::concurrent::StagePack<StageWitness, StageWitness>,
                                   ::fixy::concurrent::EdgePack<::fixy::concurrent::StageEdge<0, 1>>>>;

inline constexpr CarrierWitness kCarriers[] = {
    {^^fa::Graded, ^^fa::Graded<fa::ModalityKind::Absolute, PureDet, int>},

    {^^fp::Permission, ^^fp::Permission<PureRegionTag>},
    {^^fp::SharedPermission, ^^fp::SharedPermission<PureRegionTag>},
    {^^fp::SharedPermissionGuard, ^^fp::SharedPermissionGuard<PureRegionTag, ::foundation::brand::DefaultBrand>},
    {^^fp::SharedPermissionPool, ^^fp::SharedPermissionPool<PureRegionTag, ::foundation::brand::DefaultBrand>},
    {^^fp::ExclusiveLease, ^^fp::ExclusiveLease<PureRegionTag, PureRegionBrand>},
    {^^fp::PermSet, ^^fp::PermSet<PureRegionTag>},
    {^^fp::ReadView, ^^fp::ReadView<PureRegionTag>},
    {^^fp::WriteView, ^^fp::WriteView<PureRegionTag, PureRegionBrand>},
    {^^fp::ReadLoan, ^^fp::ReadLoan<PureRegionTag>},
    {^^fp::LentPermission, ^^fp::LentPermission<PureRegionTag>},

    {^^fe::Bg, ^^fe::Bg},
    {^^fe::Init, ^^fe::Init},
    {^^fe::Test, ^^fe::Test},
    {^^fe::Row, ^^fe::Row<>},
    {^^fe::Ctx, ^^fe::Ctx<fe::ctx_cap::Fg, fe::Row<>>},
    {^^fe::Computation, ^^fe::Computation<fe::Row<>, int>},
    {^^fe::Capability, ^^fe::Capability<fe::Effect::Alloc, fe::Bg>},
    {^^fe::ConcurrentRow, ^^fe::ConcurrentRow<fe::resource::SmBudget<32>>},

    // Each resource tag folds its own identity, so a concurrent row that
    // names one axis takes a slot apart from a row that names another.
    {^^fe::resource::SmBudget, ^^fe::resource::SmBudget<1>},
    {^^fe::resource::WarpSchedulerSlots, ^^fe::resource::WarpSchedulerSlots<1>},
    {^^fe::resource::RegistersPerWarp, ^^fe::resource::RegistersPerWarp<1>},
    {^^fe::resource::SmemBytes, ^^fe::resource::SmemBytes<1>},
    {^^fe::resource::L2Bytes, ^^fe::resource::L2Bytes<1>},
    {^^fe::resource::HbmBytes, ^^fe::resource::HbmBytes<1>},
    {^^fe::resource::HbmBandwidth, ^^fe::resource::HbmBandwidth<1>},
    {^^fe::resource::NvlinkBandwidth, ^^fe::resource::NvlinkBandwidth<1>},
    {^^fe::resource::PcieBandwidth, ^^fe::resource::PcieBandwidth<1>},
    {^^fe::resource::NicQueueBudget, ^^fe::resource::NicQueueBudget<1>},
    {^^fe::resource::NicRingDepth, ^^fe::resource::NicRingDepth<1>},
    {^^fe::resource::NicQp, ^^fe::resource::NicQp<1>},
    {^^fe::resource::NicCq, ^^fe::resource::NicCq<1>},
    {^^fe::resource::NicMr, ^^fe::resource::NicMr<1>},
    {^^fe::resource::SwitchEgressBw, ^^fe::resource::SwitchEgressBw<1>},
    {^^fe::resource::SwitchBufferCells, ^^fe::resource::SwitchBufferCells<1>},
    {^^fe::resource::TcamEntries, ^^fe::resource::TcamEntries<1>},
    {^^fe::resource::CpuCoreBudget, ^^fe::resource::CpuCoreBudget<1>},
    {^^fe::resource::LlcBytes, ^^fe::resource::LlcBytes<1>},
    {^^fe::resource::PowerWatts, ^^fe::resource::PowerWatts<1>},
    {^^fe::resource::ThermalCelsius, ^^fe::resource::ThermalCelsius<1>},
    {^^fe::resource::RackPowerKw, ^^fe::resource::RackPowerKw<1>},
    {^^fe::resource::CarbonGramsPerKwh, ^^fe::resource::CarbonGramsPerKwh<1>},

    {^^::fixy::OwnedRegion, ^^::fixy::OwnedRegion<int, PureRegionTag>},
    {^^::fixy::fn, ^^::fixy::role::PureCopy<int>},
    {^^::fixy::graded_facade, ^^::fixy::graded_facade<fa::ModalityKind::Absolute, PureDet, int>},
    {^^::fixy::WriteOnce, ^^::fixy::WriteOnce<int>},
    {^^::fixy::WriteOnceNonNull, ^^::fixy::WriteOnceNonNull<int*>},
    {^^::fixy::AppendOnly, ^^::fixy::AppendOnly<int>},
    {^^::fixy::OrderedAppendOnly, ^^::fixy::OrderedAppendOnly<int>},
    {^^::fixy::Monotonic, ^^::fixy::Monotonic<std::uint64_t>},
    {^^::fixy::BoundedMonotonic, ^^::fixy::BoundedMonotonic<std::uint32_t, 1024U>},
    {^^::fixy::WideMonotonic, ^^::fixy::WideMonotonic<1>},
    {^^::fixy::AtomicMonotonic, ^^::fixy::AtomicMonotonic<std::uint64_t>},
    {^^::fixy::Qtt, ^^::fixy::Linear<int>},
    {^^::fixy::Refinement, ^^::fixy::Refined<::fixy::positive, int>},
    {^^::foundation::core::Saturated, ^^::foundation::core::Saturated<int>},
    {^^::fixy::Secret, ^^::fixy::Secret<int>},
    {^^::fixy::Stale, ^^::fixy::Stale<int>},
    {^^::fixy::EpochVersioned, ^^::fixy::EpochVersioned<int>},
    {^^::fixy::Budgeted, ^^::fixy::Budgeted<int>},
    {^^::fixy::Tagged, ^^::fixy::Tagged<int, ::fixy::tags::trust::Verified>},
    {^^::fixy::CpuPinned, ^^CpuPinnedWitness},
    {^^::fixy::NumaPlacement, ^^NumaPlacementWitness},
    {^^::fixy::NumaPolicyPlacement, ^^NumaPolicyWitness},
    {^^::fixy::SchedClass, ^^::fixy::sched_class::Batch<int>},
    {^^::fixy::ThreadNamed, ^^::fixy::ThreadNamed<"census">},
    {^^::fixy::Machine, ^^::fixy::Machine<MachineState>},
    {^^::fixy::ClockSource, ^^::fixy::MonotonicClockBytes<int>},
    {^^::fixy::OwnedMmap, ^^::fixy::detail::SmokeOwnedMmap},
    {^^::fixy::Disjoint, ^^::fixy::Disjoint<PureRegionTag, ::foundation::brand::DefaultBrand, SplitSiteName, 2>},
    {^^::fixy::SharedRegion, ^^::fixy::SharedRegion<int, PureRegionTag>},
    {^^::fixy::ScopedView, ^^::fixy::ScopedView<::fixy::detail::sv_test_carrier, ::fixy::detail::sv_test_tag>},
    {^^::fixy::SharedRead, ^^::fixy::SharedRead<int, PureRegionTag>},
    {^^::fixy::session::Witnessed,
     ^^::fixy::session::Witnessed<ViewInt, ::fixy::session::witness::UnderRow<PureRegionTag>>},

    {^^::fixy::session::SessionHandle, ^^::fixy::session::SessionHandle<::fixy::session::End, int>},
    {^^::fixy::session::SessionFromMachine, ^^::fixy::session::SessionFromMachine<MachineState, ::fixy::session::End>},
    {^^::fixy::session::CrashWatched, ^^CrashWatchedHandle},
    {^^::fixy::session::Recorded, ^^RecordedHandle},
    {^^::fixy::session::Replayed, ^^ReplayedHandle},
    {^^::fixy::session::CheckpointHandle, ^^CheckpointAtEnd},

    {^^::fixy::concurrent::ChaseLevDeque, ^^::fixy::concurrent::ChaseLevDeque<int, 8>},
    {^^::fixy::concurrent::MpscRing, ^^::fixy::concurrent::MpscRing<int, 8, void>},
    {^^::fixy::concurrent::MpmcRing, ^^::fixy::concurrent::MpmcRing<int, 8>},
    {^^::fixy::concurrent::SpscRing, ^^::fixy::concurrent::SpscRing<int, 8, ::fixy::row_discipline::spsc_ring>},
    {^^::fixy::concurrent::TurnWire, ^^::fixy::concurrent::TurnWire<int, int, ::fixy::row_discipline::turn_wire>},
    {^^::fixy::concurrent::StreamRing, ^^::fixy::concurrent::StreamRing<int, 8, ::fixy::row_discipline::spsc_ring>},
    {^^::fixy::concurrent::BroadcastRing,
     ^^::fixy::concurrent::BroadcastRing<int, 8, ::fixy::row_discipline::broadcast_ring>},
    {^^::fixy::concurrent::LaneRing, ^^::fixy::concurrent::LaneRing<int, 8, ::fixy::concurrent::LaneCount{2}, void>},
    {^^::fixy::concurrent::MergeRing,
     ^^::fixy::concurrent::MergeRing<int, ::fixy::concurrent::LaneCells{8}, ::fixy::concurrent::LaneCount{2}, void>},
    {^^::fixy::concurrent::BroadcastChannel, ^^BroadcastWitness},
    {^^::fixy::concurrent::BroadcastProducer, ^^BroadcastWitness::ProducerEnd},
    {^^::fixy::concurrent::BroadcastConsumer, ^^BroadcastWitness::ConsumerEnd},
    {^^::fixy::concurrent::ChunkRing,
     ^^::fixy::concurrent::ChunkRing<int, ::fixy::concurrent::ChunkBytes{128}, ::fixy::concurrent::MostChunks{4},
                                     ::fixy::row_discipline::chunk_ring>},
    {^^::fixy::concurrent::ChunkLoop, ^^ChunkLoopWitness},
    {^^::fixy::concurrent::ChunkWriter, ^^ChunkLoopWitness::WriterEnd},
    {^^::fixy::concurrent::ChunkReader, ^^ChunkLoopWitness::ReaderEnd},
    {^^::fixy::concurrent::MergeChannel, ^^MergeWitness},
    {^^::fixy::concurrent::MergeProducer, ^^MergeWitness::ProducerEnd},
    {^^::fixy::concurrent::MergeBoxProducer, ^^BoxMergeWitness::ProducerEnd},
    {^^::fixy::concurrent::MergeConsumer, ^^MergeWitness::ConsumerEnd},
    {^^::fixy::concurrent::ParkedMergeChannel, ^^ParkedMergeWitness},
    {^^::fixy::concurrent::ParkedMergeProducer, ^^ParkedMergeWitness::ProducerEnd},
    {^^::fixy::concurrent::ParkedMergeConsumer, ^^ParkedMergeWitness::ConsumerEnd},
    {^^::fixy::concurrent::ProducerPool, ^^ProducerPoolWitness},
    {^^::fixy::concurrent::ProducersAtRest, ^^ProducerPoolWitness::AtRest},
    {^^::fixy::concurrent::PermissionedChannel, ^^SpscWitness},
    {^^::fixy::concurrent::CarrierChannel, ^^SpscBoxWitness},
    {^^::fixy::concurrent::ProducerHandle, ^^SpscProducerHandleWitness},
    {^^::fixy::concurrent::ConsumerHandle, ^^SpscConsumerHandleWitness},
    {^^::fixy::concurrent::AtomicSnapshot, ^^SnapshotWitness},
    {^^::fixy::channels::swmr_session::SwmrSession, ^^SwmrWitness},
    {^^::fixy::channels::swmr_session::WriterHandle, ^^SwmrWriterHandleWitness},
    {^^::fixy::channels::swmr_session::ReaderHandle, ^^SwmrReaderHandleWitness},
    {^^::fixy::concurrent::Stage, ^^StageWitness},
    {^^::fixy::concurrent::MpmcStage, ^^MpmcStageWitness},
    {^^::fixy::concurrent::SwmrStage, ^^SwmrStageWitness},
    {^^::fixy::concurrent::Pipeline, ^^PipelineWitness},
    {^^::fixy::concurrent::PipelineDag, ^^PipelineDagWitness},

    {^^::fixy::handle::Lazy, ^^::fixy::handle::Lazy<int>},
    {^^::fixy::handle::PublishOnce, ^^::fixy::handle::PublishOnce<int>},
    {^^::fixy::handle::BrandedPublishOnce, ^^::fixy::handle::BrandedPublishOnce<int, PublishedOwner>},
    {^^::fixy::handle::PublishSlot, ^^::fixy::handle::PublishSlot<int>},
    {^^::fixy::channels::LazyEstablishedChannel,
     ^^::fixy::channels::LazyEstablishedChannel<::fixy::session::End, LazyChannelWire>},

    {^^::fixy::sched::SchedPriority, ^^::fixy::sched::SchedPriority<0>},
    {^^::fixy::spin::Gate, ^^::fixy::spin::SpinLock<PureRegionTag, ::fixy::GateLevel{1}>},
    {^^::fixy::spin::Locked, ^^::fixy::spin::BlockingLocked<int, PureRegionTag, ::fixy::GateLevel{1}>},
};

// ── Stated zeros ─────────────────────────────────────────────────────

inline constexpr std::string_view kMetafunction =
    "a compile-time metafunction: it answers a question about types and is never instantiated as a value";
inline constexpr std::string_view kPasskey =
    "a passkey: it exists only inside the one mint that may construct it and never outlives the call";
inline constexpr std::string_view kVocabulary =
    "grade vocabulary: it is the grade another carrier is spelled at, not a carrier of one";
inline constexpr std::string_view kProtocol =
    "a protocol combinator: it is the grade a session handle steps through, and the handle folds it";
inline constexpr std::string_view kPayload = "a bare payload: it holds a value and makes no claim about it";
inline constexpr std::string_view kDescriptor =
    "a single non-template runtime descriptor or cell: it makes one fixed claim, is never a template "
    "argument of a kernel signature, and has no tier to separate";
inline constexpr std::string_view kFactory =
    "a stateless factory: it hands out readings and holds nothing a key could discriminate";
inline constexpr std::string_view kGraphShape =
    "the type-level shape of a stage graph; the pipeline that runs it folds the shape as its identity";
inline constexpr std::string_view kMessageMarker =
    "a message marker of a session protocol: it names the permission one message moves, it is the payload of a "
    "Send or a Recv, and the handle that steps through the protocol folds it";
inline constexpr std::string_view kQuery =
    "a question as one type, so that a predicate of one argument can hold an armed cell: it has no member, and it "
    "is never a value";
inline constexpr std::string_view kVerdictType =
    "the reason of a subtype verdict as a type, which a diagnostic names: it is never a value in a signature";
inline constexpr std::string_view kProjectionModel =
    "a type of the projection of a global type or of its typing context: the projection computes it at compile "
    "time, and it is never a value in a signature";
inline constexpr std::string_view kDoor =
    "a door of a session mint: it has static members only, no object of it exists, and it is never a value";
inline constexpr std::string_view kModeMessage =
    "a message of the mode protocol of a Vigil: it holds no value, it is the payload of a Send, and the handle "
    "that steps through the protocol folds it";
inline constexpr std::string_view kDescriptorDoor =
    "a door of a descriptor mint: it has static members only, no object of it exists, and it is never a value";

inline constexpr StatedZero kZeros[] = {
    {^^::foundation::Pinned, "a CRTP marker base: it forbids moves on its deriver and is never a value"},
    {^^::foundation::Locked,
     "a value under a lock: the claim of a thread guards it, it lends the value only to a body, and it makes no "
     "claim that a grade carries"},
    {^^::foundation::SpinTurnDomain,
     "the domain of a count of the turns of a spin: an empty tag of a count, and no value of it exists"},
    {^^::foundation::NoObject,
     "a CRTP base of a class that holds static members only: no object of its deriver exists, so it is never a "
     "value"},
    {^^::foundation::ChannelBinding,
     "a handle's binding to its channel: a member of a handle, never a kernel signature argument"},
    {^^::foundation::BindingKey,
     "the key of a binding to a channel: it holds nothing, only the channel builds it, and it is never a kernel "
     "signature argument"},
    {^^::foundation::ChannelIdentity,
     "the identity of a channel instance, which a pipeline mint compares: never a kernel signature argument"},
    {^^::foundation::EndpointClaim,
     "the claim of one role of a channel: a member of a channel, never a kernel signature argument"},
    {^^::foundation::simd::vec, kPayload},
    {^^::foundation::simd::mask, kPayload},
    {^^::foundation::simd::ShiftCount,
     "the count of a shift of a lane, below the width of the lane, which one mint checks: an argument of a shift "
     "door, never a kernel signature argument"},
    {^^::foundation::AlignedBytes,
     "an owned block of bytes at an alignment of the run: it holds storage and makes no claim about the bytes"},
    {^^::foundation::UnwrittenBytes,
     "an owned block of bytes that no write reached: it holds storage, gives no read, and makes no claim about the "
     "bytes"},
    {^^::foundation::AnyAlignedBytes,
     "an owned block of bytes whose mint picked the alignment, or no block: it holds storage and makes no claim about "
     "the bytes"},
    {^^::foundation::ByteWindow,
     "a window of a block: the offset of its first byte and its count of bytes, and it makes no claim about the "
     "bytes"},
    {^^::foundation::ByteMove,
     "a range of a region and its offset in the next one: it makes no claim about the bytes, and the door that takes it "
     "tests it"},
    {^^::foundation::UnmovedRegion,
     "the block of a region that did not move: it holds storage and makes no claim about the bytes"},
    {^^::foundation::SwissTableBuffer,
     "the one allocation of an open-addressing table: it holds storage and makes no claim about the slots"},
    {^^::foundation::ThreadLocalRef,
     "a stateless handle onto a cell of the thread: it holds nothing, and the cell it names is process state, not a claim"},
    {^^::foundation::ThreadSlot,
     "the dense slot of a thread: a plain index that makes no claim, never a value in a kernel signature"},
    {^^::foundation::ThreadSlotKey,
     "the slot of a thread and its live generation: a plain key that makes no claim, never a value in a kernel "
     "signature"},
    {^^::foundation::ShardedCell,
     "a cell with one shard for each thread, which its adders name in place: process state, never a value in a "
     "kernel signature"},
    {^^::foundation::ShardSum, "a monoid of a sharded cell: a set of static functions, never a value"},
    {^^::foundation::ShardMax, "a monoid of a sharded cell: a set of static functions, never a value"},
    {^^::foundation::ShardMin, "a monoid of a sharded cell: a set of static functions, never a value"},
    {^^::foundation::ShardBitOr, "a monoid of a sharded cell: a set of static functions, never a value"},
    {^^::foundation::SlotOffset,
     "the offset of one cell in each slot block, which its owner holds in place: process state, never a value in a "
     "kernel signature"},
    {^^::foundation::StaticSlotCell,
     "a cell of each slot block for an object of static storage: process state, never a value in a kernel "
     "signature"},
    {^^::foundation::IdRange, "the range of ids of one slot of a domain: process state, never a value in a kernel "
                              "signature"},
    {^^::foundation::IdDomain, "a domain of the ids of the process: process state, never a value in a kernel "
                               "signature"},
    {^^::foundation::SlotRowsKey, kPasskey},
    {^^::foundation::SlotRows,
     "the rows of words of each thread slot in one reservation, which its owner holds: process state, never a value "
     "in a kernel signature"},
    {^^::foundation::process_wide,
     "the mark of CRUCIBLE_PROCESS_WIDE: the value of an annotation, and never a value in a kernel signature"},
    {^^::foundation::lifetime_bound,
     "the mark of CRUCIBLE_LIFETIMEBOUND: the value of an annotation, and never a value in a kernel signature"},
    {^^::foundation::core::FixedListSlotsDoor, "a door of FixedList to a View: static members only, never a value"},
    {^^::foundation::core::FixedHeapArrayCountDoor,
     "a door of FixedHeapArray to a View: static members only, never a value"},
    {^^::foundation::core::RunSetLayoutDoor, "a door of RunSet to a View: static members only, never a value"},
    {^^::foundation::core::TestedWindowDoor, "a door of TestedWindow to a View: static members only, never a value"},
    {^^::foundation::core::ArenaArrayDoor, "a door of BumpArena to a View: static members only, never a value"},
    {^^::foundation::core::CommittedRangeDoor, "a door of a reservation to a View: static members only, never a value"},
    {^^::foundation::core::SortRunDoor, "a door of the stable sort to a View: static members only, never a value"},
    {^^::foundation::core::ReservedRingDoor, "a door of a reserved ring to a View: static members only, never a value"},
    {^^::foundation::core::PageArrayCountDoor, "a door of a page array to a View: static members only, never a value"},
    {^^::foundation::core::RecordTableRefDoor, "a door of a record table to a Ref: static members only, never a value"},
    {^^::foundation::core::StaticTextDoor, "a door of StaticText to a TextView: static members only, never a value"},
    {^^::foundation::core::GrowTextDoor,
     "a door of HeapText and GrowText to a TextView: static members only, never a value"},
    {^^::foundation::core::PathTextDoor, "a door of PathText to a CText: static members only, never a value"},
    {^^::foundation::core::RowMismatchTextDoor,
     "a door of the text of a row mismatch to a TextView: static members only, never a value"},
    {^^::foundation::core::SurfaceVerdictTextDoor,
     "a door of SurfaceVerdict to a TextView: static members only, never a value"},
    {^^::foundation::core::LineReaderTextDoor,
     "a door of the reader of lines to a TextView: static members only, never a value"},
    {^^::foundation::core::ForeignTextDoor,
     "a door of mint_foreign_text to a TextView: static members only, never a value"},
    {^^::foundation::core::RegionRefDoor,
     "a door of the Region family to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::ArrayRefDoor,
     "a door of the read verbs of the owners to the body of get of a run and to the stage of enumerate(): static "
     "members only, never a value"},
    {^^::foundation::core::SegmentRefDoor,
     "a door of SegmentPrefix to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::BrandedRefDoor,
     "a door of the cursor of a branded view to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::WalkRefDoor,
     "a door of the stage of a zip to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::OneOfRefDoor, "a door of OneOf to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::WindowLoanRefDoor,
     "a door of WindowLoan to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::SlotMapRefDoor,
     "a door of SlotMap to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::ImmortalRefDoor,
     "a door of Immortal to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::ArenaRefDoor,
     "a door of BumpArena and Epoch to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::KeptRefDoor,
     "a door of ArenaKept and KeptSlot to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::HeapScopeRefDoor,
     "a door of HeapScope to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::ScopedViewRefDoor,
     "a door of ScopedView to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::ChaseLevDequeRefDoor,
     "a door of ChaseLevDeque to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::WorkerPoolRefDoor,
     "a door of PoolHost to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::MergeRingRefDoor,
     "a door of MergeRing to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::SpscSplitRefDoor,
     "a door of the mints of a split to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::SchedProofRefDoor,
     "a door of the frames of a scheduling proof to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::LazyRefDoor, "a door of Lazy to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::WriteOnceRefDoor,
     "a door of the two write-once slots to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::MarkedLinkRefDoor,
     "a door of a marked link to the door of a Ref: static members only, never a value"},
    {^^::foundation::core::RegionFrameKeyDoor,
     "a door of the Region family to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::ArrayFrameKeyDoor,
     "a door of the frame doors of Array.h, also the free door of a FixedList and a SmallList, to the key of the "
     "frame doors: static members only, never a value"},
    {^^::foundation::core::BoxFrameKeyDoor,
     "a door of the frame door of a Box to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::ChoiceFrameKeyDoor,
     "a door of Option and Result to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::OneOfFrameKeyDoor,
     "a door of OneOf to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::WindowLoanFrameKeyDoor,
     "a door of WindowLoan to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::SortFrameKeyDoor,
     "a door of the sorts of Sort.h to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::ReduceFrameKeyDoor,
     "a door of the plan of a tree to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::ProtocolFrameKeyDoor,
     "a door of the writers of the images of parts to the key of the frame doors: static members only, never a "
     "value"},
    {^^::foundation::core::AlignedBytesFrameKeyDoor,
     "a door of the frame doors of the windows of a block to the key of the frame doors: static members only, never "
     "a value"},
    {^^::foundation::core::OwnedRegionFrameKeyDoor,
     "a door of the doors of a region to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::CyclicBufferFrameKeyDoor,
     "a door of CyclicBuffer to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::ColumnsFrameKeyDoor,
     "a door of the columns of one count to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::PairedFrameKeyDoor,
     "a door of a pair of an owner and its dependent to the key of the frame doors: static members only, never a "
     "value"},
    {^^::foundation::core::LapSealedFrameKeyDoor,
     "a door of a holder of laps to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::KeyedMintFrameKeyDoor,
     "a door of the mint of a holder to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::ThreadTasksFrameKeyDoor,
     "a door of the thread doors to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::ParallelForFrameKeyDoor,
     "a door of the runner of a parallel loop to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::GrainRangeKeyDoor,
     "a door of the runner of a grain loop to the constructor of a range of grains: static members only, never a "
     "value"},
    {^^::foundation::core::LaneRingFrameKeyDoor,
     "a door of LaneRing to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::MergeRingFrameKeyDoor,
     "a door of MergeRing to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::BroadcastRingFrameKeyDoor,
     "a door of BroadcastRing to the key of the frame doors: static members only, never a value"},
    {^^::foundation::core::StaticStorageBrand,
     "the brand of a Ref of an object of static storage: it is empty, names no instance and is only a template "
     "argument"},
    {^^::foundation::core::Option, kPayload},
    {^^::foundation::core::NoValue, "the marker of an empty Option: it holds nothing, and no Option holds it"},
    {^^::foundation::core::Site,
     "the place of a call in a report: the argument of a fatal exit, never a value in a kernel signature"},
    {^^::foundation::core::Fmt,
     "the text of a report and its place: the argument of a fatal exit, never a value in a kernel signature"},
    {^^::foundation::core::niche, kMetafunction},
    {^^::foundation::core::niche_key,
     "the proof that the storage of an Option reads a niche: it lives for one call, and holds nothing"},
    {^^::foundation::core::niche_statement,
     "the mark of a niche statement: a static member of a niche or of a payload, and never a value in a signature"},
    {^^::foundation::core::niche_builders,
     "the list of the builders of a niche: a static member of a payload, empty, and never a value in a signature"},
    {^^::foundation::core::total_order_statement,
     "the mark of an order that is strict and total: a static member of its class, and it holds nothing"},
    {^^::foundation::core::NicheStatementPlace,
     "the place of a niche statement: it lives for one construction of the mark, and holds one bool"},
    {^^::foundation::core::OptionCursor,
     "the position of a loop over an Option: it lives inside the loop, and it is never a value in a signature"},
    {^^::foundation::core::OwnerStateMark,
     "the marker of an owner state: a member type that opts a state in to the owner core, and never a value"},
    {^^::foundation::core::allocation_place,
     "the statement of a place of storage: an annotation on the class of its token, and never a value"},
    {^^::foundation::core::NoHeapStorage,
     "the facts of an owner state with no storage of the heap: a member type of the state, and never a value"},
    {^^::foundation::core::ends_only_its_parts,
     "the annotation of a class whose destructor gives back no block that its parts do not show: it holds nothing"},
    {^^::foundation::core::OwnerHomes,
     "the list of the home namespaces of a roster of owner states: it lives at compile time, and holds nothing"},
    {^^::foundation::core::OwnerCore,
     "the protected base of an owner of storage: it holds the state of its owner, and is never a value of its own"},
    {^^::foundation::core::emptied_key,
     "the proof that the storage of an Option builds an emptied owner: it lives for one call, and holds nothing"},
    {^^::foundation::core::Box,
     "an owned allocation of one object: it holds storage and makes no claim about what the object holds"},
    {^^::foundation::core::Hole,
     "the owned storage of one object with no object in it: it holds storage and makes no claim about a value"},
    {^^::foundation::core::ForeignBlock,
     "an owned block that foreign code can keep by its address: it holds storage and makes no claim about the bytes"},
    {^^::foundation::core::TakeNote,
     "the note of the refused takes of one owner: it lives with the construction of its owner, and is never a value in "
     "a kernel signature"},
    {^^::foundation::core::Immortal,
     "the storage of one object of the whole process: it holds storage, makes no claim about the object, and is "
     "never a value in a kernel signature"},
    {^^::foundation::core::Seat,
     "the holder of the value of a loop: it holds its payload from its mint to its take, makes no claim about the "
     "payload, and is never a value in a kernel signature"},
    {^^::foundation::core::BoxWord,
     "the object of a Box that one authority holds: one address that its authority claims, and never a value in a "
     "kernel signature"},
    {^^::foundation::core::BoxCell,
     "the address of the object of a box word in a ring cell or in the bits of a slot: one address that its "
     "authority opens, and never a value in a kernel signature"},
    {^^::foundation::core::box_word_key,
     "the proof that a member of the authority calls a door of a box word: it lives for one call, and holds nothing"},
    {^^::foundation::core::BoxCellUncheckedBorrowKey, kPasskey},
    {^^::foundation::core::PowerOfTwoKey, kPasskey},
    {^^::foundation::core::MarkedAddressKey, kPasskey},
    {^^::foundation::core::BoxCellUncheckedBorrowKeyGrant,
     "the grant of the key of the unchecked borrow of a box cell: each specialization has a static member only, no "
     "object of it exists, and it is never a value"},
    {^^::foundation::core::box_owner_key,
     "the proof that a member of the owner calls the owner door of its Box: it lives for one call, and holds "
     "nothing"},
    {^^::foundation::core::BumpArena,
     "the blocks of an arena: it holds storage and makes no claim about the objects in it"},
    {^^::foundation::core::SharedArena,
     "the writer of an arena that ends with its last share: it holds storage and makes no claim about the objects in "
     "it"},
    {^^::foundation::core::ArenaKept,
     "one share of a shared arena with one object of it: an owner, as a Box is, and it makes no claim about what the "
     "object holds"},
    {^^::foundation::core::KeptSlot,
     "a slot of an object of an arena that owns a share: a cell of its object, which makes no claim that a grade "
     "carries"},
    {^^::foundation::core::KeptWord,
     "a word of a table that owns a share: a cell of its object, which makes no claim that a grade carries"},
    {^^::foundation::core::ReplacedShares,
     "the shares that a table keeps for its readers: it holds them until the table ends, and is never a value in a "
     "kernel signature"},
    {^^::foundation::core::kept_word_key,
     "the proof that a member of the authority replaces the share of a word: it lives for one call, and holds nothing"},
    {^^::foundation::core::kept_slot_key,
     "the proof that a member of the holder builds a slot: it lives for the construction of the slot, and holds "
     "nothing"},
    {^^::foundation::core::ArenaBuilds,
     "the base of the doors make, array, build_array and write_array of a BumpArena: it holds no member, and it is "
     "never a value in a signature"},
    {^^::foundation::core::ArenaRun, "a run of elements of an arena: a borrow, as a View is"},
    {^^::foundation::core::ArenaPosition,
     "the position of one object in its arena: an identity, a block and an offset, and never a value in a kernel "
     "signature"},
    {^^::foundation::core::ArenaBlockSize,
     "the size of the blocks of an arena: a count of bytes above zero, and never a value in a kernel signature"},
    {^^::foundation::core::ArenaBuildKey,
     "the key of the build of one object of an arena: it lives for one constructor, and never a value in a kernel "
     "signature"},
    {^^::foundation::core::RunReadKey,
     "the key of the read verbs to the run of an owner: it lives for one call of a verb, and never a value in a "
     "kernel signature"},
    {^^::foundation::core::carrier_brand,
     "the brand that a door gives for an object of a class: a type function, never a value"},
    {^^::foundation::core::Ref,
     "a borrow of one object: it owns nothing and makes no claim about what the object holds"},
    {^^::fixy::handle::published_key,
     "the proof that mint_published builds a Published: it lives for one call, and holds nothing"},
    {^^::fixy::handle::PublishedObject,
     "a borrow of one object that its stage published: it owns nothing and makes no claim about what the object "
     "holds"},
    {^^::foundation::core::Link,
     "an optional borrow of one object: it owns nothing and makes no claim about what the object holds"},
    {^^::foundation::core::LinkCursor,
     "the position of a loop over a Link: it lives inside the loop, and it is never a value in a signature"},
    {^^::foundation::core::ConstCopyGate,
     "the member that gives a borrow its copy: it holds no value, and it is never a value in a signature"},
    {^^::foundation::core::FrameLink,
     "a slot of one link of an arena object: an optional borrow that owns nothing and makes no claim about what the "
     "object holds"},
    {^^::foundation::core::FrameRunSlot,
     "a slot of one run of an arena object: a borrow, as a View is, that makes no claim about its elements"},
    {^^::foundation::core::FrameRunSetSlot,
     "a slot of a set of runs of an arena object: a table of counts and borrows of runs, which makes no claim about "
     "their elements"},
    {^^::foundation::core::StoredRuns,
     "the indexes of the runs that one store of a frame filled: it holds nothing, and the indexes are its type"},
    {^^::foundation::core::FrameRef,
     "a borrow of one object that a frame of an arena made: it lives in the frame and owns nothing"},
    {^^::foundation::core::FrameElement,
     "a borrow of one element of a run of a frame of an arena: it lives in the frame and owns nothing"},
    {^^::foundation::core::FrameRun,
     "a run of elements that a frame of an arena made: a borrow, as a View is, that lives in the frame"},
    {^^::foundation::core::BrandedFrameRun,
     "a run of a frame of an arena with the brand of one branded scope: a borrow, as a View is, that lives in the "
     "frame and in the scope"},
    {^^::foundation::core::FramePartition,
     "runs of a frame of an arena cut into the parts of each index of one branded scope, and the words of the "
     "plan of the parts: a borrow, as a View is, that lives in the frame and in the scope"},
    {^^::foundation::core::PartitionPlan,
     "the counts and the starts of the parts of each index of one branded scope, in a scratch arena: a borrow, as "
     "a View is, that lives in the scope"},
    {^^::foundation::core::PartShape, "the positions of the counts of a part shape: a tag type with no state"},
    {^^::foundation::core::RunShapes, "the shape of each run of a partition: a tag type with no state"},
    {^^::foundation::core::ArenaSeal,
     "the runs that one frame of an arena sealed for a parcel: it lives in the body of the frame, and it is never a "
     "value in a kernel signature"},
    {^^::foundation::core::ArenaFrame,
     "the frame of one arena: it lives in the frame of its door and holds a borrow of the arena"},
    {^^::foundation::core::ArenaFrameDoor, "the door of the frames of an arena: static members only, never a value"},
    {^^::foundation::core::ArenaParcel,
     "the Box of an arena and the runs of a frame on it: it owns storage and makes no claim about the elements"},
    {^^::foundation::core::RefMut,
     "the unique borrow of one object in a frame door: it owns nothing and makes no claim about what the object "
     "holds"},
    {^^::foundation::core::LoanKey,
     "the key of the frames of the keyed owners of one brand: it is empty, holds no value and makes no claim about "
     "what an owner holds"},
    {^^::foundation::core::MintedBrand,
     "the proof that the mint of a keyed owner of one brand runs: it is empty and is only an argument of a maker"},
    {^^::foundation::core::WholeMove,
     "the key of the move of an owner together with its holder: only a move constructor gets one at compile time, it is "
     "empty, and it is never a value in a kernel signature"},
    {^^::foundation::core::HolderKey,
     "the one key of a holder, a private member of the holder: it is empty, holds no value and makes no claim about "
     "what the owner holds"},
    {^^::foundation::core::loan_key_mark,
     "the annotation of a loan key and of a keyed owner: it is empty and is never a value in a signature"},
    {^^::foundation::core::no_loan_key_mark,
     "the annotation of an owner with no key: it is empty and is never a value in a signature"},
    {^^::foundation::core::keeps_own_borrows,
     "the mark of a handle whose doors store only borrows of its own brand: an empty tag that holds nothing"},
    {^^::foundation::core::filled_by_frame,
     "the mark of a slot that only the store of an arena frame fills: an empty tag that holds nothing"},
    {^^::foundation::core::synchronized_by_proof,
     "the mark of a synchronized class whose doors keep no borrow that a caller gives: an empty tag that holds "
     "nothing"},
    {^^::foundation::core::written_by_proof,
     "the mark of a class that writes only with the proof of one thread: an empty tag that holds nothing"},
    {^^::foundation::core::Writes, "a list of members that a role writes, in a type: it is never a value"},
    {^^::foundation::core::WritesArenaLinks,
     "a list of members whose links go into an arena of the owner, in a type: it is never a value"},
    {^^::foundation::core::WritesShared, "a list of members that some roles write, in a type: it is never a value"},
    {^^::foundation::core::Reads, "a list of members that a role reads, in a type: it is never a value"},
    {^^::foundation::core::AtRest,
     "a list of members that code uses while no role runs, in a type: it is never a value"},
    {^^::foundation::core::PartRole, "the lists of the members of one role, in a type: it is never a value"},
    {^^::foundation::core::Beside, "the lists of the threads of no role, in a type: it is never a value"},
    {^^::foundation::core::PartPlan, "the plan of the roles of an owner, in a type: it is never a value"},
    {^^::foundation::core::OwnerParts,
     "a borrow of the members of an owner that one role uses: it owns nothing and makes no claim about what the "
     "members hold"},
    {^^::foundation::core::stated_address,
     "the mark of a class whose void* is an address that no reader follows: an empty tag that holds nothing"},
    {^^::foundation::core::calls_erased,
     "the mark of a class that calls a callable whose type it hides: an empty tag that holds nothing"},
    {^^::foundation::core::family_base,
     "the mark of the base class of a class family: an empty tag that holds nothing"},
    {^^::foundation::core::ClassFamily,
     "the statement of a class family as a type: a member alias of its base names it, and it is never a value"},
    {^^::foundation::core::family_member, "one row of the statement of a class family as a type: it is never a value"},
    {^^::foundation::core::FamilyRole,
     "the tag of a class of a family for the constructor of its base: it lives for one build, and it is never a "
     "value in a kernel signature"},
    {^^::foundation::core::names_data_bytes,
     "the statement of a class whose own pointers to void name bytes of data and no object: an empty tag that "
     "holds nothing"},
    {^^::foundation::core::owns_its_storage,
     "the annotation of an owner that holds its storage through pointers that no caller sets: it is empty and is "
     "never a value in a signature"},
    {^^::foundation::core::outside_when,
     "the annotation of the carrier of a source, which the record of the bytes of a type reads: it holds nothing"},
    {^^::foundation::core::fills_union, "the annotation of a class whose bytes only fill a union: it holds nothing"},
    {^^::foundation::core::counted_slots,
     "the annotation of a union whose holder counts its live slots: it holds nothing"},
    {^^::foundation::core::FactSet, "a set of facts of the record of a type, which lives in a constant evaluation"},
    {^^::foundation::core::ByteRun, "one run of the record of a type, which lives in a constant evaluation"},
    {^^::foundation::core::ByteFacts,
     "the record of the bytes of a type, which lives in a constant evaluation and is never a value of the program"},
    {^^::foundation::core::clear_door,
     "the annotation of the clear door of a class that a holder of a secret clears: it is empty and is never a "
     "value in a signature"},
    {^^::foundation::core::secret_payload,
     "the annotation of a class whose value is a secret, which the typed release doors read: it is empty and is "
     "never a value in a signature"},
    {^^::foundation::core::StoreFact,
     "the stores of a copy or of a fill, which a caller names as the last argument of a door: it is empty, and the "
     "door ends before a kernel has a signature"},
    {^^::foundation::core::keeps_storage_in_move,
     "the annotation of an owner whose move leaves its storage at its address: it is empty and is never a value in a "
     "signature"},
    {^^::foundation::core::keeps_its_blocks,
     "the annotation of an owner whose members keep each block: it is empty and is never a value in a signature"},
    {^^::foundation::core::dispatch_brand,
     "the annotation of a brand that no holder takes: it is empty and is never a value in a signature"},
    {^^::foundation::core::Unkeyed,
     "the brand of an owner with no key: it is empty, names no instance and is only a template argument"},
    {^^::foundation::KeyedBytes,
     "a block of bytes that opens its windows only with its key: it holds storage and makes no claim about what the "
     "bytes hold"},
    {^^::foundation::KeyedBytesOwner,
     "the maker of a keyed block: it is empty and is only an argument of the mint of a keyed owner"},
    {^^::foundation::core::CallRef,
     "a borrow of one callable: it owns nothing, it lives in a frame, and it is never a value in a kernel signature"},
    {^^::foundation::core::ErasedAddress,
     "the address of one object whose type a holder erases: it changes from run to run, so it is never a value in a "
     "kernel signature"},
    {^^::foundation::core::ErasedCall,
     "a frame and the function that reads it: it borrows the frame and changes from run to run, so it is never a "
     "value in a kernel signature"},
    {^^::foundation::core::Address,
     "the address of one object for an alignment query: it changes from run to run, so it is never a value in a "
     "kernel signature"},
    {^^::foundation::core::AddressKey,
     "the key of an address for a lookup: it changes from run to run, so it is never a value in a kernel "
     "signature"},
    {^^::foundation::core::RunAddress,
     "the address of a run of data: it changes from run to run, so it is never a value in a kernel signature"},
    {^^::foundation::core::DataAddress,
     "the address of a run of data and its device: the address changes from run to run, so it is never a value in "
     "a kernel signature"},
    {^^::foundation::core::ForeignAddressKey,
     "the key of an address that a foreign ABI gave: it changes from run to run, so it is never a value in a kernel "
     "signature"},
    {^^::foundation::core::Identity,
     "the run-time identity of one brand instance: it changes from run to run, so it is never a value in a kernel "
     "signature"},
    {^^::foundation::core::UniqueIdentity,
     "the identity of a right that one holder has: it changes from run to run, so it is never a value in a kernel "
     "signature"},
    {^^::foundation::core::UniqueValue,
     "a value that one holder has: it only moves, and a move empties the source, so it is never a value in a kernel "
     "signature"},
    {^^::foundation::core::Alloc, kGradeVocabulary},
    {^^::foundation::core::IO, kGradeVocabulary},
    {^^::foundation::core::Block, kGradeVocabulary},
    {^^::foundation::core::Nondet, kGradeVocabulary},
    {^^::foundation::core::Atomic,
     "a cell that two threads share: its value is process state, and the cell is never a kernel signature argument"},
    {^^::foundation::core::CasRefusal, kPayload},
    {^^::foundation::core::SoleWriter,
     "the proof of the one writer of a cell: a token with no bytes, which makes no claim about a value"},
    {^^::foundation::core::sole_writer_key, kPasskey},
    {^^::foundation::core::StaticHolderKey, kPasskey},
    {^^::foundation::core::atomic_word, kMetafunction},
    {^^::foundation::core::atomic_word_key,
     "the proof that a cell makes a value from a word: it lives for one call, and holds nothing"},
    {^^::foundation::core::Result,
     "the value or the error of a partial operation: the result of a call, never a value in a kernel signature"},
    {^^::foundation::core::Err, "the mark of an error: it converts to a Result and makes no claim about the error"},
    {^^::foundation::core::closed_tag, "the annotation of a class that holds the tag of a sum: it holds nothing"},
    {^^::foundation::core::open_values,
     "the annotation of an enumeration whose each value of the underlying type is a value: it holds nothing"},
    {^^::foundation::core::free_door,
     "the annotation of a function that frees the storage of an ended object: it holds nothing"},
    {^^::foundation::core::erasure_door,
     "the annotation of the function that erases the type of an address: it holds nothing"},
    {^^::foundation::core::narrowing_door,
     "the annotation of a function that narrows a number on purpose: it holds nothing"},
    {^^::foundation::core::derive_protocol,
     "the annotation of a class that takes equal, order, hash and its codec from its parts: it holds nothing"},
    {^^::foundation::core::local_part,
     "the annotation of a member whose value is local to one process: it holds nothing"},
    {^^::foundation::core::pad_part, "the annotation of a member of explicit padding: it holds nothing"},
    {^^::foundation::core::decodes_each_image,
     "the annotation of a class whose each image is a value, so decode can write its parts: it holds nothing"},
    {^^::foundation::core::equal_parts,
     "the annotation of a class whose own == compares each part with equal: it holds nothing"},
    {^^::foundation::core::ieee_equality,
     "the annotation of a class whose own == compares a float by IEEE 754: it holds nothing"},
    {^^::foundation::core::equal_bytes,
     "the annotation of a class whose own == is the identity of each of its bytes: it holds nothing"},
    {^^::foundation::core::DecodeFault,
     "the error of a decode of an image: a reason and a byte offset, and never a value in a kernel signature"},
    {^^::foundation::core::Unit, "the value of a Result that holds no value: it holds nothing"},
    {^^::foundation::core::OneOf,
     "one value of a closed set of types: the result of a call, never a value in a kernel signature"},
    {^^::foundation::core::LengthMismatch,
     "the error of an operation of two runs of different counts, such as a copy or try_zip: it holds nothing"},
    {^^::foundation::core::TreeStep, "one combine of the plan of a tree or of a scan: the nodes of its two operands, "
                                     "and it makes no claim about their values"},
    {^^::foundation::core::GrainTag,
     "the tag of the id of a grain of a run: an incomplete class that an Id names, and never a value"},
    {^^::foundation::core::GrainPlan, kPayload},
    {^^::foundation::core::GrainRange,
     "a range of grains of one run with the one writer of their outputs: the argument of a grain door, which a mint "
     "or the runner of a grain loop gives, and never a value in a kernel signature"},
    {^^::foundation::core::CheckedSegments,
     "the segments of one run with the one writer of their outputs: the argument of a segment door, which a mint or "
     "the cut of a loop gives, and never a value in a kernel signature"},
    {^^::foundation::core::Comparator, "one compare-exchange of a sorting network: two positions, and it makes no "
                                       "claim about the elements"},
    {^^::foundation::core::Ascending,
     "the order in which a smaller value stands first: a template argument of a counter, and it holds nothing"},
    {^^::foundation::core::Descending,
     "the order in which a larger value stands first: a template argument of a counter, and it holds nothing"},
    {^^::foundation::core::ByElement,
     "the key of an element that is the element: a template argument of an ordered log, and it holds nothing"},
    {^^::foundation::core::KeyOrder,
     "the order of a sort by the key of each element: it holds the projection to the key, the argument of a sort, "
     "and it is never a value in a kernel signature"},
    {^^::foundation::core::CacheLine, "a layout wrapper: it aligns its cell and makes no claim about the cell"},
    {^^::foundation::core::Tally, kDescriptor},
    {^^::foundation::core::Counter, "the writer of a count, a tag in the type of a cell: it holds nothing"},
    {^^::foundation::core::ThreadClaim, "the writer of a claim cell, a tag in the type of a cell: it holds nothing"},
    {^^::foundation::core::SoleFiller,
     "the writer of a cell of one filler, a tag in the type of a cell: it holds nothing"},
    {^^::foundation::core::CasLost, "the error of a swap whose failure reads with relaxed order: it holds nothing"},
    {^^::foundation::core::RingCells,
     "the plain cells of a ring: process state that the protocol of the ring orders, never a value in a kernel "
     "signature"},
    {^^::foundation::core::RingCell,
     "one plain cell of a ring: process state that a turn word orders, never a value in a kernel signature"},
    {^^::foundation::core::TurnLines,
     "the lines of one direction of a dialog: process state that the turns of the wire order, never a value in a "
     "kernel signature"},
    {^^::foundation::core::TurnCount,
     "the turn of a message of a dialog, a number modulo four: a plain value that makes no claim"},
    {^^::foundation::core::WorkChain,
     "the end of a chain of multiplies, which orders two accesses of one thread: its number has no meaning and no "
     "claim"},
    {^^::foundation::core::WorkStepDomain, "the tag of a count of multiplies: it holds no value"},
    {^^::foundation::core::StreamLines,
     "the cells of a ring line by line, with the count of its producer: process state that the protocol of the ring "
     "orders, never a value in a kernel signature"},
    {^^::foundation::core::CompilerBarrier,
     "the policy of the owner side of a gate, which only a template argument names, never a value"},
    {^^::foundation::core::RecallGate,
     "the two marks between an owner thread and a recall: process state, never a value in a kernel signature"},
    {^^::foundation::core::ProcessorLight,
     "the policy of the owner side of a gate, which only a template argument names, never a value"},
    {^^::foundation::core::ProcessorFence,
     "the barrier of a recall that runs the fence of its processor: it holds no value and makes no claim"},
    {^^::foundation::core::ClosedGates,
     "the closed gates of one barrier, each with a value: process state in the frame of a walk, never a value in a "
     "kernel signature"},
    {^^::foundation::core::GateListDoor, "the door of a list to its closed gates: static members only, never a value"},
    {^^::foundation::core::GateBarrierDoor,
     "the door of a closed gate to its last step: static members only, never a value"},
    {^^::foundation::TestGateBarrier,
     "the barrier of a recall in a test, with the body that it runs: it exists for one call, never a value in a "
     "kernel signature"},
    {^^::foundation::core::ClosedGate,
     "the right to the barrier of one recall, which a thread holds for some instructions: process state, never a "
     "value in a kernel signature"},
    {^^::foundation::core::SettledGate,
     "the right to the last step of one recall, which a thread holds for some instructions: process state, never a "
     "value in a kernel signature"},
    {^^::foundation::core::RecallSlots,
     "slots of one owner thread behind a gate: process state, never a value in a kernel signature"},
    {^^::foundation::core::View,
     "a borrow of a run of elements: it owns nothing and makes no claim about what the elements hold"},
    {^^::foundation::core::ViewCursor,
     "the position of a loop over a View: it lives inside the loop, and it is never a value in a signature"},
    {^^::foundation::core::CyclicCursor,
     "the position of a loop that goes around a run, such as the cursor of a replay: a member of its holder, and it "
     "is never a value in a kernel signature"},
    {^^::foundation::core::Walk,
     "a lazy chain of steps over a borrowed run: it owns nothing, it lives in the expression of its chain, and it "
     "is never a value in a kernel signature"},
    {^^::foundation::core::RunSet,
     "a borrow of some runs of elements and their counts: it owns nothing and makes no claim about what the "
     "elements hold"},
    {^^::foundation::core::ArenaRunSet,
     "a RunSet whose runs are runs of an arena: the brand names the owner of the runs, and it makes no claim about "
     "what the elements hold"},
    {^^::foundation::core::RunOf, "the element type and the slot of one run of a RunSet: it holds no value"},
    {^^::foundation::core::TextView,
     "a borrow of a run of characters: it owns nothing and makes no claim about what the characters hold"},
    {^^::foundation::core::CText,
     "a borrow of a run of characters with a terminating zero: it owns nothing and makes no claim about what the "
     "characters hold"},
    {^^::foundation::core::StaticText,
     "the name of a run of characters with static storage and a terminating zero: it owns nothing and makes no "
     "claim about what the characters hold"},
    {^^::foundation::core::ForeignText,
     "a borrow of a run of characters that a foreign ABI gives: it owns nothing, and its type keeps only the source "
     "of the characters until the tag of a boundary replaces it"},
    {^^::foundation::core::FixedText,
     "an owned buffer of characters: it holds storage and makes no claim about what the characters hold"},
    {^^::foundation::core::ParseError,
     "the error of a parse() of a text: a kind and a position in the text, and never a value in a kernel "
     "signature"},
    {^^::foundation::core::Hex,
     "an argument of a report: an unsigned value and the count of its digits, and never a value in a kernel "
     "signature"},
    {^^::foundation::core::HexBytes,
     "an argument of a report: a borrow of the bytes that it writes, and never a value in a kernel signature"},
    {^^::foundation::core::TextLiteral,
     "a part of a join of a text: a borrow of a string literal with a bound of its characters, and never a value "
     "in a kernel signature"},
    {^^::foundation::core::HexText,
     "a part of a join of a text: an unsigned value and the count of its digits, and never a value in a kernel "
     "signature"},
    {^^::foundation::core::DecimalText,
     "a part of a join of a text: an integer whose decimal digits the join writes, and never a value in a kernel "
     "signature"},
    {^^::fixy::os::LineReader,
     "the reader of the lines of standard input: it owns a buffer of characters and makes no claim about what a "
     "line holds, and it is never a value in a kernel signature"},
    {^^::fixy::os::LineTooLong,
     "the error of a line longer than the buffer of its reader: it holds nothing, and it is never a value in a "
     "kernel signature"},
    {^^::foundation::core::WordCursor,
     "a cursor of the words of a text: a borrow of a run of characters, as a TextView, that owns nothing and makes "
     "no claim about what a word holds"},
    {^^::fixy::os::FileLinesError, kPayload},
    {^^::fixy::os::FileLinesRead, kPayload},
    {^^::fixy::os::LongLine,
     "the domain of a count of the lines longer than the buffer of a reader: an empty tag of a count, and no value "
     "of it exists"},
    {^^::fixy::os::HostReadError, kPayload},
    {^^::fixy::os::UnknownClock,
     "the domain of a count of the clocksources that no enumerator names: an empty tag of a count, and no value of "
     "it exists"},
    {^^::fixy::os::TimekeepingFacts, kPayload},
    {^^::fixy::os::IdleFacts, kPayload},
    {^^::fixy::os::IdleState, kPayload},
    {^^::fixy::os::ProcfsTick,
     "the domain of a count of the ticks of the clock of procfs: an empty tag of a count, and no value of it "
     "exists"},
    {^^::fixy::os::ProcfsTickRate, kPayload},
    {^^::fixy::os::CpuTimes, kPayload},
    {^^::fixy::os::CpuSteal, kPayload},
    {^^::fixy::os::TimerInterrupt,
     "the domain of a count of the interrupts of a local timer: an empty tag of a count, and no value of it exists"},
    {^^::fixy::os::CpuTimerCount, kPayload},
    {^^::fixy::os::LocalTimerCounts, kPayload},
    {^^::fixy::os::Timeslice,
     "the domain of a count of the runs of a thread on a CPU: an empty tag of a count, and no value of it exists"},
    {^^::fixy::os::ThreadSchedStat, kPayload},
    {^^::fixy::os::ProcessThreads, kPayload},
    {^^::fixy::ReleasedMapping,
     "the address and the length of the pages of a mapping that its owner released: it owns nothing and makes no "
     "claim about the bytes"},
    {^^::fixy::mmap::ReadersLive, kPayload},
    {^^::fixy::mmap::KernelWritten,
     "the brand of a region whose pages the kernel writes: it is empty, names no instance and is only a template "
     "argument"},
    {^^::fixy::mmap::LockedRegion, "the mapping inside a locked mapping: a body of the lock gets it by reference, and "
                                   "it is never a value in a signature"},
    {^^::fixy::mmap::ForeignMapRefusal,
     "the refusal of a map of a descriptor of a C library: the cause, the errno, the mapping and the exclusive back, "
     "the error of the result of a mint and never a value in a signature"},
    {^^::fixy::mmap::ForeignDescriptor,
     "the int of a descriptor that a C library opened: it owns nothing and makes no claim about the object, and it is "
     "never a value in a kernel signature"},
    {^^::fixy::mmap::LockedMmapKey, kPasskey},
    {^^::fixy::mmap::LockedMmapDoor, kDescriptorDoor},
    {^^::fixy::mmap::MapRefusal,
     "the refusal of a map of a locked mapping: the errno and the exclusive back, the error of the result of a mint "
     "and never a value in a signature"},
    {^^::fixy::mmap::SharedView,
     "a borrow of the elements of a shared mapping that another writer stores: it owns nothing and makes no claim "
     "about what the elements hold"},
    {^^::foundation::core::Fixed,
     "an argument of a report: the bits of a float and the layout of its text, and never a value in a kernel "
     "signature"},
    {^^::foundation::core::Padded,
     "an argument of a report: a text or an integer and the width of its column, and never a value in a kernel "
     "signature"},
    {^^::foundation::core::Record,
     "a product of values: it holds its parts and makes no claim about them, and a binding gives out each part"},
    {^^::foundation::core::Index,
     "the proof of an index below a count: a number whose bound is its type, and it makes no claim about an element"},
    {^^::foundation::core::StaticIndex, "the proof of a constant index: it holds nothing, and the index is its type"},
    {^^::foundation::core::LeftOut, "the fields that a rule of pairs leaves out: a tag type with no state"},
    {^^::foundation::core::ShardCut,
     "the cut of a count of items into parts of nearly one size: plain counts that make no claim about an item"},
    {^^::foundation::core::IndexCursor,
     "the position of a loop over the indexes of a count: it lives inside the loop, and it is never a value in a "
     "signature"},
    {^^::foundation::core::IndexRange,
     "the loop over the indexes of a count: it holds nothing, and it is never a value in a signature"},
    {^^::foundation::core::CyclicIndex,
     "the position of a turn over the first live positions of a count, such as the turn of a ring of lanes: a "
     "member of its holder, and it makes no claim about an element"},
    {^^::foundation::core::NoLivePosition,
     "the error of a drop of a cyclic index with no live position: it holds nothing"},
    {^^::foundation::core::Ranged,
     "an integer whose range is its type: a number, which makes no claim that a grade carries"},
    {^^::foundation::core::HandoffSlot,
     "a slot that hands one value from its filler to one taker: a cell of its payload, which makes no claim that a "
     "grade carries"},
    {^^::foundation::core::HeldTakeKey, kPasskey},
    {^^::foundation::core::HeldTakeDoor,
     "a door of a test to the key of a held take of a slot: static members only, never a value"},
    {^^::foundation::core::Backoff,
     "the delay of a retry, a number of a range: it lives in the state of its retrier, and makes no claim that a "
     "grade carries"},
    {^^::foundation::core::MpscLink,
     "the link of a node of an intrusive queue: one address that a producer writes, and it makes no claim"},
    {^^::foundation::core::IntrusiveMpscQueue,
     "an intrusive queue of many producers and one consumer: it holds links and a stub, and makes no claim about "
     "a node"},
    {^^::foundation::core::NoMpscPause, "the pause of a push that runs nothing: it holds nothing"},
    {^^::foundation::core::NodeLease,
     "the lease of a node that is in no intrusive queue: one address of a node, and it makes no claim about the "
     "node"},
    {^^::foundation::core::NonZeroCount,
     "the proof that a count of elements is not zero: a number, which makes no claim that a grade carries"},
    {^^::foundation::core::FixedArray,
     "an inline array of elements: it holds storage and makes no claim about what the elements hold"},
    {^^::foundation::core::FixedArrayOwner,
     "the maker of the FixedArray of a holder: it is empty and is only an argument of mint_keyed and of the "
     "constructor of a holder Keyed"},
    {^^::foundation::core::FixedRunDoors,
     "the base of the value doors and the element door of a FixedArray and a FixedHeapArray: it is empty, and "
     "only an owner holds it, as its base"},
    {^^::foundation::core::RunReadVerbs,
     "the base of the read verbs of an owner of a run: it is empty, and only an owner holds it, as its base"},
    {^^::foundation::core::FixedHeapArrayOwner,
     "the maker of the FixedHeapArray of a holder: it is empty and is only an argument of mint_keyed and of the "
     "constructor of a holder Keyed"},
    {^^::foundation::core::HeapArray,
     "an array of elements on the heap: it holds storage and makes no claim about what the elements hold"},
    {^^::foundation::core::FixedHeapArray,
     "an array of exactly N elements on the heap: it holds storage and makes no claim about what the elements hold"},
    {^^::foundation::core::WriteLease,
     "the write-only lease of the fresh elements of one mint: it lives in the frame of the mint, and it is never a "
     "value in a kernel signature"},
    {^^::foundation::core::ArenaWriteLease,
     "the write-only lease of the new elements of one write_array of an arena: it lives in the frame of the door, "
     "and it is never a value in a kernel signature"},
    {^^::foundation::core::FreshHeapElements,
     "the fresh storage of one mint of a HeapArray: it lives in the frame of the mint, and it is never a value in a "
     "kernel signature"},
    {^^::foundation::core::MaskedArray,
     "an array of a power-of-two count of elements on the heap: it holds storage and makes no claim about what the "
     "elements hold"},
    {^^::foundation::core::MaskedCount,
     "the count of the elements of one mint of a MaskedArray, a power of two that its boundary checked: an argument "
     "of the mint, and never a value in a kernel signature"},
    {^^::foundation::core::HeapCount,
     "the count of the elements of one mint of a HeapArray, which its boundary bounded by a layout of its element: "
     "an argument of the mint, and never a value in a kernel signature"},
    {^^::foundation::core::Keyed,
     "the holder of a keyed owner and of the one key of its frames: it holds the owner and makes no claim about "
     "what the elements hold"},
    {^^::foundation::core::Paired,
     "an owner and a value that borrows its storage, in one object that stays in place: it makes no claim about what "
     "the two hold"},
    {^^::foundation::core::ValueSource,
     "the values that the build of a Paired reads: it lives for one call of the build, and it is never a value in a "
     "kernel signature"},
    {^^::foundation::core::FixedList,
     "an inline list of at most N elements: it holds storage and makes no claim about what the elements hold"},
    {^^::foundation::core::HeapColumnsOf,
     "parallel arrays of one count on the heap: it holds storage and makes no claim about what the elements hold"},
    {^^::foundation::core::FixedColumns,
     "parallel inline arrays of at most N filled rows: it holds storage and makes no claim about what the elements "
     "hold"},
    {^^::foundation::core::ColumnsView,
     "the Views of the columns of one owner: it owns nothing and makes no claim about what the elements hold"},
    {^^::foundation::core::Sealed,
     "an object that no code changes after its construction: it holds the object and makes no claim about it"},
    {^^::foundation::core::BuildSealed,
     "the tag of the build constructor of a Sealed: it is empty, makes no claim and is never a value in a signature"},
    {^^::foundation::core::LapSealed,
     "the slots of the laps of sealed objects: it holds the objects and makes no claim about them"},
    {^^::foundation::core::SegmentList,
     "an append-only list of elements in segments on the heap: it holds storage and makes no claim about what the "
     "elements hold"},
    {^^::foundation::core::ChunkQueue,
     "a queue of rows in chunks on the heap: it holds storage and makes no claim about what the rows hold"},
    {^^::foundation::core::SegmentPrefix,
     "the first elements of a segment list, for a read: it borrows the list and makes no claim about what the "
     "elements hold"},
    {^^::foundation::core::LiveList,
     "an append-only list that one writer appends to and many readers read: it holds storage and makes no claim "
     "about what the elements hold"},
    {^^::foundation::core::SegmentCursor,
     "the position of a loop over a segment list: it lives inside the loop, and it is never a value in a signature"},
    {^^::foundation::core::SegmentRunCursor,
     "the position of a loop over the segments of a segment list: it lives inside the loop, and it is never a value "
     "in a signature"},
    {^^::foundation::core::WindowStack,
     "an inline stack of elements that lends windows: it holds storage and makes no claim about what the elements "
     "hold"},
    {^^::foundation::core::WindowLoan,
     "the loan of one window of a window stack: it lives in the scope of its loan, and it is never a value in a "
     "kernel signature"},
    {^^::foundation::core::BitSet,
     "an inline set of the indexes below a count: it holds bits and makes no claim about what the indexes name"},
    {^^::foundation::core::HeapBitSet,
     "a set of the ids of one domain on the heap: it holds bits and makes no claim about what the ids name"},
    {^^::foundation::core::AtomicBitSet,
     "a set of the keys below a count that many threads change at once: an owner that its threads hold in place, "
     "and it makes no claim about what the keys name"},
    {^^::foundation::core::SharedRow,
     "a row of objects that many threads share by design: an owner that its holder keeps in place, never a value in "
     "a kernel signature"},
    {^^::foundation::core::HeadedRow,
     "the first objects of a shared row beside a head: an owner that its holder keeps in place, never a value in a "
     "kernel signature"},
    {^^::foundation::core::RandomStream,
     "the Philox stream of one op of a region: a key of 64 bits that makes no claim about its values"},
    {^^::foundation::core::RandomSeedTag, "the tag of the seed of a random stream: it holds no value"},
    {^^::foundation::core::RandomRegionTag, "the tag of the region of a random stream: it holds no value"},
    {^^::foundation::core::RandomOpTag, "the tag of the op of a random stream: it holds no value"},
    {^^::foundation::core::RandomElementTag, "the tag of the element of a draw of a random stream: it holds no value"},
    {^^::foundation::core::RandomDrawTag, "the tag of the number of a draw of one element: it holds no value"},
    {^^::foundation::core::FrameSegments,
     "the parts of checked segments that the frame of a loop keeps: a borrow of the frame, never a value"},
    {^^::foundation::core::IndexOrder,
     "an inline set of the indexes below a count in the order of their inserts: it holds bits and indexes and makes "
     "no claim about what the indexes name"},
    {^^::foundation::core::BitCursor,
     "the position of a walk over the indexes of a bit set: it lives inside the loop, and it is never a value in a "
     "signature"},
    {^^::foundation::core::BitKeys,
     "the walk of the keys of a bit set that the frame door with_keys lends: it lives in the call of the door, and it "
     "is never a value in a signature"},
    {^^::foundation::core::PackedWord,
     "one unsigned word of bit fields: it holds bits and makes no claim about what the fields name"},
    {^^::foundation::core::BitField,
     "the tag and the width of one field of a packed word: it holds no value, and it is never a value in a "
     "signature"},
    {^^::foundation::core::SmallList,
     "a list of elements inline and then on the heap: it holds storage and makes no claim about what the elements "
     "hold"},
    {^^::foundation::core::SlotMap,
     "a table of values behind generational keys on the heap: it holds storage and makes no claim about what the "
     "values hold"},
    {^^::foundation::core::SlotDomain,
     "the domain of the keys of a slot map: an empty tag that names a tag and a brand, and no value of it exists"},
    {^^::foundation::core::SlotKey,
     "the key of one value of a slot map: the run-time identity of the map and the word of a slot, so it changes from "
     "run to run and is never a value in a kernel signature"},
    {^^::foundation::core::SlotMapIdentity,
     "the run-time identity of the slots of one slot map: a word of the identity counter of the process, so it "
     "changes from run to run and is never a value in a kernel signature"},
    {^^::foundation::core::SlotWalk,
     "a walk over the values of a slot map: it borrows the map, lives inside the loop, and is never a value in a "
     "signature"},
    {^^::foundation::core::SlotCursor,
     "the position of a walk over the values of a slot map: it lives inside the loop, and it is never a value in a "
     "signature"},
    {^^::foundation::core::SlotGeneration,
     "the generation of one slot of a table with keys in each of its states: a count of the starts and the ends of "
     "the values of the slot, which is state of a run and never a value in a kernel signature"},
    {^^::foundation::core::FreeGeneration,
     "the generation of a slot that can take a value: state of a run of a table with keys, and never a value in a "
     "kernel signature"},
    {^^::foundation::core::LiveGeneration,
     "the generation of a slot that holds a value: a part of a key or a handle of that value, which is state of a "
     "run of a table with keys and never a value in a kernel signature"},
    {^^::foundation::core::WithHolder,
     "a word of a member that tells when its block ends: no object of it exists, so it is never a value"},
    {^^::foundation::core::UntilReplaced,
     "a word of a member that tells when its block ends: no object of it exists, so it is never a value"},
    {^^::foundation::core::GrowTextOf,
     "a text on the heap that grows: it holds characters and makes no claim about them"},
    {^^::foundation::core::HeapTextOf,
     "the characters of a text on the heap after its last append: it holds characters and makes no claim about "
     "them"},
    {^^::foundation::core::BrandedIndex,
     "the proof of an index below the count of one branded scope: it lives inside the scope, and it is never a value "
     "in a kernel signature"},
    {^^::foundation::core::BrandedView,
     "the View of one branded scope: it owns nothing, and it lives inside the body of the scope"},
    {^^::foundation::core::BrandedViewMut,
     "the writer of the run of one branded scope: it owns nothing, and it lives inside the body of the scope"},
    {^^::foundation::core::BrandedElement,
     "the brand of a borrow of an element of one branded scope: an empty tag, never a value"},
    {^^::foundation::core::ColumnRows,
     "the rows of one branded scope over some columns: it owns nothing, and it lives inside the body of the scope"},
    {^^::foundation::core::StridedView,
     "a borrow of the elements of a tensor at their strides in one run: it owns nothing and makes no claim about "
     "what the elements hold"},
    {^^::foundation::core::StridedIndex,
     "the coordinates of an index below the sizes of one strided scope: it lives inside the scope, and it is never a "
     "value in a kernel signature"},
    {^^::foundation::core::BrandedStridedView,
     "the strided view of one strided scope: it owns nothing, and it lives inside the body of the scope"},
    {^^::foundation::core::ShapeMismatch,
     "the error of a walk over strided views of different sizes: it holds nothing"},
    {^^::foundation::core::ViewMut,
     "the unique borrow of the run of an owner in a frame door: it owns nothing, it lives inside the body of the "
     "frame, and it makes no claim about what the elements hold"},
    {^^::foundation::core::ViewMutChunks,
     "the chunks of a split of a unique borrow: it owns nothing, it lives inside the body of the frame, and it makes "
     "no claim about what the elements hold"},
    {^^::foundation::core::StridedViewMut,
     "the unique borrow of the elements of the run of a frame at their strides: it owns nothing, it lives inside the "
     "body of the frame, and it makes no claim about what the elements hold"},
    {^^::foundation::core::ScopedObjectBrand,
     "the brand of a borrow of an object that states the brand of a scope: an empty tag, never a value"},
    {^^::foundation::core::Lives, "the row of the lives that a value depends on: an empty list, never a value"},
    // The walk of rows of foundation/core/StridedRows.h.
    {^^::foundation::core::RowViewBrand, "the brand of one view of one walk of rows: an empty tag, never a value"},
    {^^::foundation::core::RowIndex,
     "the number of a row of one walk of rows: it lives inside the body of the walk, and it is never a value in a "
     "kernel signature"},
    {^^::foundation::core::RowCount,
     "the count of the positions of a row of one walk of rows: it lives inside the body of the walk, and it is never "
     "a value in a kernel signature"},
    {^^::foundation::core::RowStep,
     "a position of a row of one walk of rows: it lives inside the body of the walk, and it is never a value in a "
     "kernel signature"},
    {^^::foundation::core::RowOffset,
     "the offset of a row in one view of a walk of rows: it lives inside the body of the walk, and it is never a "
     "value in a kernel signature"},
    {^^::foundation::core::RowSteps,
     "the counted loop over the positions of a row of one walk of rows: it lives inside the body of the walk"},
    {^^::foundation::core::RowView,
     "a view of one walk of rows: it owns nothing, it lives inside the body of the walk, and it makes no claim about "
     "what the elements hold"},
    {^^::foundation::core::StridedRow,
     "one row of a walk of rows: it reads the offsets of the row loop, lives for one call of the body, and is never "
     "a value in a kernel signature"},
    {^^::foundation::core::Full,
     "the error of a push into a full owner: it holds nothing, or the linear value of the push, and makes no claim"},
    {^^::foundation::core::LendCount,
     "the count of the open lends of an owner: a member of that owner, and it makes no claim about what the owner "
     "holds"},
    {^^::foundation::core::NoLendCount,
     "the count of an owner that lends nothing: it holds no byte and makes no claim about what the owner holds"},
    // The FP mode.
    {^^::foundation::core::FpMode,
     "the three settings of the FP control register: a template argument of a kernel context, which states it in "
     "its type, and no value of a kernel signature"},
    // The Scalar family.
    {^^::foundation::core::WideProduct, kPayload},
    {^^::foundation::core::Bounds,
     "a proof that a range has lo <= hi and no NaN: the argument of clamp, never a value in a kernel signature"},
    {^^::foundation::core::Quantity,
     "a number with a unit: its unit is a part of its type, and it makes no claim that a grade carries"},
    {^^::foundation::core::Id, "a number whose kind is its tag: an id, which makes no claim that a grade carries"},
    {^^::foundation::core::PowerOfTwo,
     "a power of two whose domain is its tag, such as an alignment: a checked number, which makes no claim that a "
     "grade carries"},
    {^^::foundation::core::Stamp,
     "a point on a clock whose domain is its tag, such as a time in nanoseconds: a value, which makes no claim "
     "that a grade carries"},
    {^^::foundation::core::Budget,
     "a cap of a count of one domain and its spent part, such as the byte cap of a cache: a value of one owner, "
     "which makes no claim that a grade carries"},
    {^^::foundation::core::MarkedAddress,
     "an address with a mark in its low bits, such as the head of a bin: an address word of its domain, and never a "
     "value in a kernel signature"},
    {^^::foundation::core::Strict,
     "a number whose arithmetic ends the process on an overflow: a value, which makes no claim that a grade carries"},
    {^^::foundation::core::Side,
     "a value in a role: the role is a part of its type, and it makes no claim that a grade carries"},
    {^^::foundation::core::Digest, "a hash whose kind is its tag: a value, which makes no claim that a grade carries"},
    // The EnumMatch family.
    {^^::foundation::core::Enumerators,
     "a stated set of enumerators: a template argument of an arm of match_enum, never a value in a kernel signature"},
    {^^::foundation::core::EnumArm,
     "an arm of match_enum: it holds the body of the arm for one call of the match, and it makes no claim"},
    {^^::foundation::core::OtherArm,
     "the arm otherwise of match_enum: it holds the body of the arm for one call of the match, and it makes no "
     "claim"},
    {^^::foundation::core::Hash256, "the 32 bytes of a keyed hash: a value, which makes no claim that a grade carries"},
    {^^::foundation::core::KeyedHashKeyBytes,
     "the 32 bytes of the key of a keyed hash: a value, which makes no claim that a grade carries"},
    {^^::foundation::core::StorageFloatOf,
     "the bits of a value of a storage format of a float: a number, which makes no claim that a grade carries"},
    // The domain proofs.
    {^^::foundation::core::ValueProof,
     "the result of a proof over each value of a small integer type at compile time: a constant of a check file, "
     "never a value in a kernel signature"},
    {^^::foundation::core::PairProof,
     "the result of a proof over each pair of two 8-bit types at compile time: a constant of a check file, never a "
     "value in a kernel signature"},
    {^^::foundation::core::DomainReport,
     "the text of the report of a domain proof, the message of a static_assert: never a value in a kernel "
     "signature"},
    {^^::foundation::core::BuildMessage,
     "a text of the build as the message of a static_assert: its reads are consteval, so it is never a value in a "
     "kernel signature"},
    {^^::foundation::core::Philox4x32,
     "the counter-based generator: a holder of static functions and constants, never a value in a kernel signature"},
    {^^::foundation::core::SurfaceVerdict,
     "the answer of the protocol check of a family type: a text of a constant evaluation, never a value in a "
     "kernel signature"},
    {^^::foundation::core::DereferenceProtocol,
     "a grant of the protocol check: an argument of a template, and never a value in a kernel signature"},
    {^^::foundation::core::CursorProtocol,
     "a grant of the protocol check: an argument of a template, and never a value in a kernel signature"},

    {^^fa::is_graded_specialization, kMetafunction},
    {^^fa::graded_modality, kMetafunction},
    {^^fa::grade_key, kPasskey},
    {^^fa::any_authority,
     "the default door of Graded, which names no door: it holds no value, and a type that holds it admits the key "
     "of each authority"},
    {^^fa::graded_from_call_t,
     "the tag that selects the keyed door of Graded that builds the value in place: it holds no value, and the door "
     "takes a grade_key beside it"},

    {^^fp::split_into,
     "the children of a split, as the arguments of one type: a tag names it in a member alias, and it is never a value"},
    {^^fp::Unsplit, kVocabulary},
    {^^fp::Slice, kVocabulary},
    {^^fp::perm_mint_key, kPasskey},
    {^^fp::scope_mint_key, kPasskey},
    {^^fp::federation_admission_key, kPasskey},
    {^^fp::SingletonClaim, "the claim of the one live holder of a tag: a member of its owner for the life of the "
                           "owner, and it is never a value in a signature"},
    {^^fp::FederationAdmission, "the verifier of federation handshakes: it holds the local key and the replay window, "
                                "the peer tokens that it admits fold, and it is never a value in a signature"},
    {^^::fixy::concurrent::PermissionForkThreads,
     "the holder of the fork body: it has static members only, no object of it exists, and it is never a value"},

    {^^fe::EffectRowLattice, "the lattice over effect rows: a grade, where the row it grades is what folds"},
    {^^fe::is_cap_type, kMetafunction},
    {^^fe::cap_permitted_row, kMetafunction},
    {^^fe::cap_mint_key, kPasskey},
    {^^fe::main_thread,
     "the brand of the main thread of the process: a thread source names it, it holds no value, and it is never a "
     "value"},
    {^^fe::MainThreadKey, kPasskey},
    {^^fe::MainThreadKeyGrant,
     "the grant of the key of the main thread: it has static members only, no object of it exists, and it is never "
     "a value"},
    {^^fe::calling_thread,
     "the brand of the thread that calls, with no name: a context of a bare source names it, it holds no value, and "
     "it is never a value"},
    {^^fe::child_thread,
     "the brand of the thread of one body of a thread door: a thread source names it, it holds no value, and it is "
     "never a value"},
    {^^::fixy::observe::TimingSink,
     "a store of counts of the counter of the core: a body writes it with no context, so it carries no row, and a "
     "read of it takes the tag of Nondet"},
    {^^fe::KernelCall,
     "the token of one call of a kernel: run_kernel makes it and the kernel takes it by reference, so it is never a "
     "value, and the context that it names holds the row"},
    {^^fe::ResourceTagDescriptor, kPayload},
    {^^fe::concurrent_row_value, kMetafunction},
    {^^fe::concurrent_row_descriptors, kMetafunction},
    {^^fe::EffectMask,
     "a set of effect atoms read at run time, from a sample or from bytes on the wire: its type names no row, and bits_from_row projects a row into it"},
    {^^fe::ThreadClaimCell,
     "the claim of one thread on one object: a member of the object that it guards, it neither copies nor moves, so "
     "it is never a kernel signature argument"},

    {^^::fixy::AxisRecord,
     "the row of one axis in the table of fixy/Axis.h: it exists only at compile time, and it is never a value"},
    {^^::foundation::core::Bits, kPayload},
    {^^::fixy::is_writeonce, kMetafunction},
    {^^::fixy::is_writeoncenonnull, kMetafunction},
    {^^::fixy::is_already_linear, kMetafunction},
    {^^::fixy::is_already_consume_disciplined, kMetafunction},
    {^^::fixy::IsPositive, kVocabulary},
    {^^::fixy::IsNonNegative, kVocabulary},
    {^^::fixy::IsNonZero, kVocabulary},
    {^^::fixy::IsZero, kVocabulary},
    {^^::fixy::IsNonNull, kVocabulary},
    {^^::fixy::IsPowerOfTwo, kVocabulary},
    {^^::fixy::IsNonEmpty, kVocabulary},
    {^^::fixy::Aligned, kVocabulary},
    {^^::fixy::InRange, kVocabulary},
    {^^::fixy::BoundedAbove, kVocabulary},
    {^^::fixy::LengthGe, kVocabulary},
    {^^::fixy::ExactSize, kVocabulary},
    {^^::fixy::BoundedBelow, kVocabulary},
    {^^::fixy::DivisibleBy, kVocabulary},
    {^^::fixy::retag_policy, kMetafunction},
    {^^::foundation::core::Cyclic, kPayload},
    {^^::fixy::CyclicBuffer, kPayload},
    {^^::fixy::CyclicBufferOwner,
     "the maker of a keyed CyclicBuffer: it is empty and is only an argument of the mint of a keyed owner"},
    {^^::fixy::concurrent::SpscEnd,
     "an end of an SPSC owner: the Ref of the owner and the state of one side, a member of its split and never a "
     "kernel signature argument"},
    {^^::fixy::concurrent::RefusedLend,
     "the refusal of a lend door: the body that no door called, the error of the result of a call and never a "
     "kernel signature argument"},
    {^^::fixy::concurrent::RefusedLaneLend,
     "the refusal of the producer door of a lanes channel: the token of the lane and the body that no door called, "
     "the error of the result of a call and never a kernel signature argument"},
    {^^::fixy::concurrent::LanesBuildKey,
     "the key of a lanes channel and of its first set of tokens: an empty class that only the mint and its parts "
     "build, and it lives for one call"},
    {^^::fixy::concurrent::LanesChannelParts,
     "the result of the mint of a lanes channel: the channel and the right to its first set of tokens, a local of "
     "its caller and never a kernel signature argument"},
    {^^::fixy::concurrent::SpscSplitBrand,
     "the brand of the Ref of an end: an empty class that is never a value, and the end folds it"},
    {^^::foundation::core::MarkedLink,
     "the word of a slot that two threads share: empty, a mark or a link, the value of an atomic cell of a channel "
     "and never a kernel signature argument"},
    {^^::fixy::concurrent::ParkedChannel,
     "the parked form of a channel: the channel and the event counts of its waits, an owner of a background "
     "stage and never a kernel signature argument"},
    {^^::fixy::concurrent::ParkedProducerHandle,
     "the producer handle of a frame of a parked channel, which a body holds and never a kernel signature argument"},
    {^^::fixy::concurrent::ParkedConsumerHandle,
     "the consumer handle of a frame of a parked channel, which a body holds and never a kernel signature argument"},
    {^^::fixy::concurrent::PushRefused,
     "the refusal of a push of a parked wire that moves its items: the item back and the reason, a value that the "
     "caller takes and never a kernel signature argument"},
    {^^::fixy::concurrent::GivenBack,
     "the refusal of a send that moves its item: the item back and the case, a value that the caller takes and "
     "never a kernel signature argument"},
    {^^::fixy::concurrent::StealMiss,
     "a steal of a deque that took no item: an empty class of the empty deque or of a lost race, a value that the "
     "thief takes and never a kernel signature argument"},
    {^^::fixy::concurrent::DequeFull,
     "the refusal of a push into a full deque: the item back, a value that the owner takes and runs inline, and "
     "never a kernel signature argument"},
    {^^::fixy::concurrent::RefusedFork,
     "the refusal of a fork whose threads did not start: the error number and the parent, a value that the caller "
     "takes and never a kernel signature argument"},
    {^^::fixy::concurrent::SpscSplit,
     "the split of an SPSC owner: the Box of the owner and its two ends, which a body borrows through a frame door"},
    {^^::fixy::concurrent::SpscHeldSplit,
     "the held split of an SPSC owner: the Box of the owner and its two sides, a member of its holder and never a "
     "kernel signature argument"},
    {^^::fixy::concurrent::SpscHeldSide,
     "one side of a held split: the end of the side, which a body borrows through the door of the side"},
    {^^::fixy::concurrent::SpscEndKey,
     "the key of the constructor of an end: an empty class that lives for one construction inside a split"},
    {^^::fixy::concurrent::SpscBuildKey,
     "the key of the build of a split and its tokens: an empty class that only the door of the mint builds"},
    {^^::fixy::concurrent::SpscFrameKey,
     "the key of the member doors of a split: an empty class that only a frame door builds, and it lives for one "
     "call of the door"},
    {^^::fixy::concurrent::SpscEndPair,
     "the pair of the two ends of one split: two references that only a pair door builds, and it lives for one "
     "call of the door"},
    {^^::fixy::concurrent::spsc_no_statement,
     "the annotation of a split that states no transfer fact: an empty class that is never a value"},
    {^^::fixy::concurrent::ChannelFrameKey,
     "the key of the claim doors of a channel: an empty class that only a frame door builds, and it lives for one "
     "call of the door"},
    {^^::fixy::concurrent::CarrierCellKey,
     "the key of the seal and the open of a payload carrier: an empty class that only a carrier channel builds, and "
     "it lives for one call of the door"},
    {^^::fixy::concurrent::BoxWordCarrier,
     "the carrier of the word of a Box in a carrier channel: a class of static doors that is never a value"},
    {^^::fixy::channels::swmr_session::SwmrFrameKey,
     "the key of the claim doors of a session: an empty class that only a frame door builds, and it lives for one "
     "call of the door"},
    {^^::fixy::concurrent::SpscSplitParts,
     "the result of the split mint: the split and the token of each side, which a binding takes apart at once"},
    {^^::fixy::concurrent::SpscSideToken,
     "the token of one side of a split: the Identity of its mint, a linear authority that a frame door takes and "
     "never a kernel signature argument"},
    {^^::fixy::concurrent::DequeBottom,
     "the role of the bottom cell of a work-stealing deque: an empty class that the proof of its writer names"},
    {^^::fixy::concurrent::DequeEndBrand,
     "the brand of the Ref of an end of a deque: an empty class that is never a value, and the end folds it"},
    {^^::fixy::concurrent::DequeEnds,
     "the result of the mint of the ends of a deque: the OwnerEnd and a StealerEnd, which a binding takes apart"},
    {^^::fixy::WideStart,
     "the start of a WideMonotonic: a value below the start limit that the count takes at its mint or reset, and the "
     "count folds its claim"},
    {^^::fixy::WideStep,
     "the step of a WideMonotonic: a value of one thru its bound that the count adds, and the count folds its claim"},
    {^^::fixy::duplicate_atom_on, kMetafunction},
    {^^::fixy::malformed_atom, kMetafunction},
    {^^::fixy::unholdable_payload, kMetafunction},
    {^^::fixy::is_fn, kMetafunction},
    {^^::fixy::PathTraversal, kVocabulary},
    {^^::fixy::RegionScopeDoor,
     "the scope door of a region tag: static private members only, no object of it exists, and it is never a value"},
    {^^::fixy::SplitParts, "a return bundle of a Disjoint witness and its shards, destructured at the call "
                           "site; each member folds on its own"},
    {^^::fixy::split_parts_for_, kMetafunction},
    {^^::fixy::VersionSource, "the owner of the versions of one kind of value: only a context that owns Init mints "
                              "it, it stays beside the values it stamps, and it is never a template argument of a "
                              "kernel signature"},
    {^^::fixy::VersionStamp, "a proof of one version that a source issued: it goes by reference into the "
                             "constructor of an EpochVersioned, which folds the version, and it is never a value "
                             "in a signature"},
    {^^::fixy::BudgetAuthority, "the owner of the budgets of a process: only a context that owns Init mints it, "
                                "and it is never a template argument of a kernel signature"},
    {^^::fixy::BudgetStamp, "a proof of one budget that an authority granted: the constructor of a Budgeted "
                            "spends it and folds the budget, and it is never a value in a signature"},
    {^^::fixy::SequenceSource, "the owner of the sequence of one producer: only a context that owns Init mints it, "
                               "it stays beside the values it grades, and it is never a template argument of a "
                               "kernel signature"},
    {^^::fixy::SequenceStamp, "a proof of one position that a source issued: it goes by reference into a door of "
                              "Stale, which folds the grade, and it is never a value in a signature"},

    {^^::fixy::session::Send, kProtocol},
    {^^::fixy::session::Recv, kProtocol},
    {^^::fixy::session::Select, kProtocol},
    {^^::fixy::session::Sender, kProtocol},
    {^^::fixy::session::AnonymousPeer, kProtocol},
    {^^::fixy::session::Offer, kProtocol},
    {^^::fixy::session::Loop, kProtocol},
    {^^::fixy::session::Continue, kProtocol},
    {^^::fixy::session::Rec, kProtocol},
    {^^::fixy::session::Var, kProtocol},
    {^^::fixy::session::As, "a pair of the role map of a sub-protocol call: it names two roles at the type level and "
                            "holds nothing"},
    {^^::fixy::session::End, kProtocol},
    {^^::fixy::session::VendorPinned, kProtocol},
    {^^::fixy::session::Retired, kProtocol},
    {^^::fixy::session::label_since,
     "the annotation of the first version of a label: it marks a type, it holds the version and makes no claim, and "
     "it is never a template argument of a kernel signature"},
    {^^::fixy::session::label_until,
     "the annotation of the version that drops a label: it marks a type, it holds the version and makes no claim, "
     "and it is never a template argument of a kernel signature"},
    {^^::fixy::session::Versions,
     "the versions that a versioned protocol speaks: the value of a Versioned, which holds two numbers and makes no "
     "claim"},
    {^^::fixy::session::Versioned, kProtocol},
    {^^::fixy::session::VersionRefusal,
     "the refusal of the agreement on a version: a kind, a version and a digest of the peer, the error of the open "
     "door, never a template argument of a kernel signature"},
    {^^::fixy::session::RefusedCarrier,
     "the refusal of the versioned open door: the reason and the carrier that no session took, the error of the "
     "result of a call and never a kernel signature argument"},
    {^^::fixy::session::HelloFrame,
     "what a hello frame says: two versions and a digest, which the hello exchange reads before a session, never a "
     "template argument of a kernel signature"},
    {^^::fixy::session::Named, kProtocol},
    {^^::fixy::session::UnknownWord,
     "the payload of the Otherwise arm of an Offer: no endpoint sends it, it holds nothing, and the handle that "
     "steps through the protocol folds it"},
    {^^::fixy::session::OtherwiseEntry,
     "the entry of the Otherwise arm: a word and the handle after the arm, which the handler takes apart at once, "
     "and the handle in it folds on its own"},
    {^^::fixy::session::UnknownLabel,
     "the refusal of a word that no branch names on a carrier that leaves its process: the word and the Resource "
     "back, a value that the caller takes and never a kernel signature argument"},
    {^^::fixy::session::Crash,
     "the crash label of a session protocol: no endpoint sends it, an Offer receives it when a peer crashes, and "
     "the handle that steps through the protocol folds it"},
    {^^::fixy::session::PeerMsg,
     "a message of a projected local protocol: it names a peer and a label beside its payload, it is the payload "
     "of a Send or a Recv, and the handle that steps through the protocol folds it"},
    {^^::fixy::session::Labelled,
     "a message of the binary view of a projected protocol: it names a label beside its payload, it is the "
     "payload of a Send or a Recv, and the handle that steps through the protocol folds it"},
    {^^::fixy::session::SessionHandleBase,
     "the base every session handle derives from: it is never held by value, and the handle folds.  It "
     "publishes the Stepping modality without a resource, so hashing it directly is a hard error"},
    {^^::fixy::session::LentOut, kVocabulary},
    {^^::fixy::session::BorrowedIn, kVocabulary},
    {^^::fixy::session::Transferable, kMessageMarker},
    {^^::fixy::session::Returned, kMessageMarker},
    {^^::fixy::session::Borrowed, kMessageMarker},
    {^^::fixy::session::Released, kMessageMarker},
    {^^::fixy::session::DelegatedSession, kMessageMarker},
    {^^::fixy::session::Delegate, kProtocol},
    {^^::fixy::session::Accept, kProtocol},
    {^^::fixy::session::HandleFactory,
     "the builder of every session handle: it has static members only, no object of it exists, and it is never a "
     "value"},
    {^^::fixy::session::StoppedSend,
     "the result of a send with a stop test, taken apart at once by its caller: the handle in it folds on its own, "
     "and the payload that it can hold back is a bare payload"},
    {^^::fixy::session::TestChannelEnds,
     "the two ends of a test channel, taken apart at once by a structured binding of the test: each handle in it "
     "folds on its own"},
    {^^::fixy::session::UntrackedChannel,
     "the refusal of a channel that the watch cannot track: the two Resources back, a value that the caller takes "
     "and never a kernel signature argument"},
    {^^::fixy::session::ChannelResources,
     "the two Resources of a refused channel, taken apart at once by a structured binding of the caller: each "
     "Resource in it folds on its own"},
    {^^::fixy::session::Stopped,
     "an arm of the result of a receive with a stop test, taken apart at once by its caller: the handle in it folds "
     "on its own"},
    {^^::fixy::session::SessionMintDoor,
     "the door of the session mints to the handle factory: it has static members only, no object of it exists, "
     "and it is never a value"},
    {^^::fixy::session::DelegationDoor,
     "the door of the delegation mint: it has static members only, no object of it exists, and it is never a value"},
    {^^::fixy::session::CheckpointDoor,
     "the door of the checkpoint mint: it has static members only, no object of it exists, and it is never a value"},
    {^^::fixy::session::HandleKey,
     "the passkey of every handle constructor: only the handle factory makes one, for one call, and it is never "
     "stored or a template argument of a kernel signature"},
    {^^::fixy::session::SessionOpenKey,
     "the passkey of the builders that open a session: only the door of the mints makes one, for one call, and it "
     "is never stored or a template argument of a kernel signature"},
    {^^::fixy::session::ProtocolChannel,
     "the lines of a channel in a frame of its mint: an owner that two threads reach through their homes, never a "
     "value in a kernel signature"},
    {^^::fixy::session::ChannelSelf, "the tag of the side of a channel that runs the protocol: it holds no value"},
    {^^::fixy::session::ChannelPeer, "the tag of the side of a channel that runs the dual: it holds no value"},
    {^^::fixy::session::ProtocolPole,
     "the end of a channel that a session owns: a borrow of the home of its side, never a value in a kernel "
     "signature"},
    {^^::fixy::session::protocol_pole_protocols,
     "the pole table of the channel of a protocol: static members only, and no object of it exists"},
    {^^::fixy::session::ProtocolChannelBrand, "the brand of each borrow of a channel in its mint: it holds no value"},
    {^^::fixy::session::ChannelHomeBrand, "the brand of each borrow of the home of a side: it holds no value"},
    {^^::fixy::session::ChannelMessage,
     "one message of a direction of a protocol with its kind: a plain value of a cell of a channel, never a value in "
     "a kernel signature"},
    {^^::fixy::session::MessageBound,
     "the most messages under way in one direction of a protocol: a count that the compiler reads, never a value in a "
     "kernel signature"},
    {^^::fixy::session::MessageBounds,
     "the bounds of the two directions of a protocol, which the compiler reads, never a value in a kernel signature"},
    {^^::fixy::session::MessageKind,
     "the word of a message and the type of its value: an argument of the type of a message at compile time, and no "
     "claim"},
    {^^::fixy::session::MintSite,
     "the place of the call of a session mint: a constant that the handle keeps for its reports, never a value in "
     "a kernel signature"},
    {^^::fixy::session::HandleSite,
     "the file and the line of the mint of a session that the policy of a handle keeps for its reports, never a "
     "value in a kernel signature"},
    {^^::fixy::session::DelegationKey,
     "the passkey of the DelegatedSession constructor: only the delegation door makes one, for one call, and it is "
     "never stored or a template argument of a kernel signature"},
    {^^::fixy::session::SharedReader,
     "a reader's share of a pool that a message carries: it is the payload of a Send or a Recv, and the handle "
     "that steps through the protocol folds it"},
    {^^::fixy::session::DeclassifyOnSend,
     "a message carrier of a classified value: it is the payload of a Send or a Recv, and the handle that steps "
     "through the protocol folds it"},
    {^^::fixy::session::CTPayload,
     "a message carrier of a constant-time value: it is the payload of a Send or a Recv, and the handle that steps "
     "through the protocol folds it"},
    {^^::fixy::session::constant_time_value,
     "an annotation that marks a class as a constant-time value; it is never a value in a signature"},
    {^^::fixy::session::ContentAddressed,
     "a message carrier of a value that the recipient can already hold by its content: it is the payload of a Send "
     "or a Recv, and the handle that steps through the protocol folds it"},
    {^^::fixy::session::PermHold,
     "the hold of the tokens that one session endpoint owns: it stays on the thread of that endpoint beside the "
     "handle, and it is never a template argument of a kernel signature"},
    {^^::fixy::session::HoldFactory,
     "the builder of every hold and of each of its transitions: it has static members only, no object of it "
     "exists, and it is never a value"},
    {^^::fixy::session::HoldSlots,
     "the slots of the tokens of one permission set: a session handle or a hold keeps them in a private member on "
     "the thread of its endpoint, and they are never a template argument of a kernel signature"},
    {^^::fixy::session::is_permission_classified, kMetafunction},
    {^^::fixy::session::payload_perm_delta, kMetafunction},
    {^^::fixy::session::no_label_t,
     "the trying write of a local choice: it writes nothing and holds nothing, and it is a transport argument, never "
     "a value in a kernel signature"},
    {^^::fixy::session::is_plain_payload, kMetafunction},
    {^^::fixy::session::protocol_delivered_regions, kMetafunction},
    {^^::fixy::session::MoveOnlyResource,
     "an empty member that deletes the copy of a session Resource: it holds nothing, makes no claim, and is "
     "never a value in a signature"},
    {^^::fixy::session::side_relation,
     "a registration of the registry of the side relations: it names a concept at compile time, and it is "
     "never a value in a signature"},
    {^^::fixy::session::pole_table,
     "a registration of the registry of the pole tables: it names a class template at compile time, and it is "
     "never a value in a signature"},
    {^^::fixy::session::MachineLease,
     "the Resource of one view of a machine bridge: it reaches the state of the machine of the bridge for the "
     "span of the view, makes no claim, and is never a value in a signature"},

    {^^::fixy::session::SubtypeQuery, kQuery},
    {^^::fixy::session::is_sync_subtype, kMetafunction},
    {^^::fixy::session::SubtypeOk, kVerdictType},
    {^^::fixy::session::SubtypeRejection, kVerdictType},
    {^^::fixy::session::AsyncSubtypeQuery, kQuery},
    {^^::fixy::session::is_async_subtype, kMetafunction},

    {^^::fixy::session::Stop, kProtocol},
    {^^::fixy::session::ReliableSet, kVocabulary},
    {^^::fixy::session::CrashCoverage, kQuery},

    {^^::fixy::session::Commit, kProtocol},
    {^^::fixy::session::Roll, kProtocol},
    {^^::fixy::session::Abort, kProtocol},
    {^^::fixy::session::CheckpointPair, kQuery},
    {^^::fixy::session::CheckpointFrame, kVocabulary},

    {^^::fixy::session::Queued, kProjectionModel},
    {^^::fixy::session::OutQueue, kProjectionModel},
    {^^::fixy::session::Projected, kProjectionModel},
    {^^::fixy::session::NotProjectable, kProjectionModel},
    {^^::fixy::session::EveryRoleReliable, kVocabulary},
    {^^::fixy::session::is_projection_failure, kMetafunction},
    {^^::fixy::session::RoleState, kProjectionModel},
    {^^::fixy::session::TypingContext, kProjectionModel},
    {^^::fixy::session::ContextFault,
     "the fault of the marked system of a typing context: it holds a reflection, so it is a value of a constant "
     "evaluation only, and it is never a value in a signature"},
    {^^::fixy::session::CrashLiveness, kQuery},
    {^^::fixy::session::is_crash_live_by_construction, kMetafunction},
    {^^::fixy::session::is_live_by_construction, kMetafunction},
    {^^::fixy::session::Implementability, kQuery},
    {^^::fixy::session::is_implementable_on, kMetafunction},

    {^^::fixy::session::CrashWitness, kPayload},
    {^^::fixy::session::CrashReporter,
     "the one author of the reports of one crash cell: it holds a pointer to the cell, a report consumes it, and "
     "it is never a template argument of a kernel signature"},
    {^^::fixy::session::CrashWriter,
     "the one writer of the message count of one pair crash cell: it holds a pointer to the cell, a crash mint "
     "consumes it, and it is never a template argument of a kernel signature"},
    {^^::fixy::session::CrashCellCore, kDescriptor},
    {^^::fixy::session::CrashCell,
     "the crash cell of one pair of roles: its type names the pair so that a mint takes the cell of its own pair, "
     "and it is never a template argument of a kernel signature"},
    {^^::fixy::session::NoThirdRole,
     "the receiver of a crash session that sends to no third role: it names no cell, and it is a template argument "
     "of a crash writer only"},
    {^^::fixy::session::CrashSession, kQuery},
    {^^::fixy::session::CrashSend,
     "the result of a crash-watched send, destructured at the call site: the handle in it folds on its own, and "
     "the payload that it can hold back is a bare payload"},
    {^^::fixy::session::CrashSessionDoor, kDoor},

    {^^::fixy::session::SessionTagKind,
     "the kind of the session of an event log: an empty class that an Id names, and never a value"},
    {^^::fixy::session::RoleTagKind,
     "the kind of the role of a session event: an empty class that an Id names, and never a value"},
    {^^::fixy::session::SchemaHashKind,
     "the kind of the hash of a payload type: an incomplete class that a Digest names, and never a value"},
    {^^::fixy::session::PayloadHashKind,
     "the kind of the hash of a payload value: an incomplete class that a Digest names, and never a value"},
    {^^::fixy::session::RecoveryPathHashKind,
     "the kind of the hash of a recovery path: an incomplete class that a Digest names, and never a value"},
    {^^::fixy::session::StateHashKind,
     "the kind of the hash of a protocol or a saved state: an incomplete class that a Digest names, and never a "
     "value"},
    {^^::fixy::session::InnerPermSetHashKind,
     "the kind of the hash of a moved permission set: an incomplete class that a Digest names, and never a value"},
    {^^::fixy::session::BranchKind,
     "the kind of the branch of a choice in a session event: an incomplete class that an Id names, and never a "
     "value"},
    {^^::fixy::session::StepKind,
     "the kind of the step of a session event: an empty class that an Id names, and never a value"},
    {^^::fixy::session::CipherEventOrderTag,
     "the tag of the place of a persistence event: an incomplete class that an Id names, and never a value"},
    {^^::fixy::session::SessionEvent,
     "one record of a session event log: it holds the fields of one step, and it makes no claim about a value"},
    {^^::fixy::session::SessionEventLog, kDescriptor},
    {^^::fixy::session::SessionEventWriter,
     "the one writer of one session event log: it holds a pointer to the log, a recorder mint consumes it, and it "
     "is never a template argument of a kernel signature"},
    {^^::fixy::session::PersistedSessionEventLog, kDescriptor},
    {^^::fixy::session::RestoredSessionEventLog, kDescriptor},
    {^^::fixy::session::PersistedSessionEventWriter,
     "the one writer of one persisted session log: it holds the writer of the log, the mint of a recorder that "
     "hashes by number consumes it, and it is never a template argument of a kernel signature"},
    {^^::fixy::session::hashes_by_name, kVocabulary},
    {^^::fixy::session::hashes_by_number, kVocabulary},
    {^^::fixy::session::EventLogDecodeFailure, kPayload},
    {^^::fixy::session::ImageIndexKind,
     "the kind of the place of a payload image: an incomplete class that an Id names, and never a value"},
    {^^::fixy::session::ImageLengthKind,
     "the kind of the count of bytes of a payload image: an incomplete class that an Id names, and never a value"},
    {^^::fixy::session::ImageRef, kPayload},
    {^^::fixy::session::StepIdKeyFn,
     "the stateless key that orders an event log: it reads the step of an event and holds nothing"},

    {^^::fixy::session::RecordingDoor, kDoor},
    {^^::fixy::session::ReplayDoor, kDoor},
    {^^::fixy::session::ReplayCursor,
     "the Resource of a replayed handle: it holds a prefix of a log and the places of the next event and image, and "
     "it makes no claim about a value"},

    {^^::fixy::session::vigil_mode::mode_tag, kVocabulary},
    {^^::fixy::session::vigil_mode::ModeRecordingToCompiled, kModeMessage},
    {^^::fixy::session::vigil_mode::ModeCompiledToRecording, kModeMessage},
    {^^::fixy::session::vigil_mode::ModeCell, kDescriptor},
    {^^::fixy::session::vigil_mode::ModeWriter,
     "the one writer of a mode cell: it holds the identity of its mint, a write of the cell takes it by "
     "reference, and it is never a template argument of a kernel signature"},
    {^^::fixy::session::vigil_mode::ModeLease,
     "the Resource of a session over the mode cell: it holds the address of the cell and the lent writer, the "
     "handle that holds it folds its protocol, and it is never a template argument of a kernel signature"},

    {^^::fixy::concurrent::payload_row, kMetafunction},
    {^^::fixy::concurrent::payload_row_under, kMetafunction},
    {^^::fixy::concurrent::payload_family_rule,
     "a rule that a layer gives the payload row walk at compile time: it names a family and the arguments that "
     "the walk reads, and it is never a value in a signature"},
    {^^::fixy::concurrent::StageArity, kMetafunction},
    {^^::fixy::topology::Topology, "a measured description of the host, read by the scheduler and never a "
                                   "template argument of a kernel signature"},
    {^^::fixy::concurrent::WorkBudget, kPayload},
    {^^::fixy::concurrent::HostFacts, "the facts of a host that the parallelism rule reads, from the topology or "
                                      "from a test, and never a template argument of a kernel signature"},
    {^^::fixy::concurrent::ParallelismDecision, kPayload},
    {^^::fixy::concurrent::ParallelismRule,
     "the parallelism rule: it has static members only, no object of it exists, and it is never a value"},
    {^^::fixy::concurrent::TreeSumParts, "a return bundle of a parallel tree sum and its region of slots, destructured "
                                         "at the call site; each member folds on its own"},
    {^^::fixy::concurrent::TreeReduceParts, "a return bundle of a parallel tree reduce and its region of slots, "
                                            "destructured at the call site; each member folds on its own"},
    {^^::fixy::concurrent::TreeScanParts, "a return bundle of the result of a parallel scan and its region of "
                                          "carries, destructured at the call site; each member folds on its own"},
    {^^::fixy::concurrent::ProcessCpuClaims,
     "the type of the one table of claimed CPUs of the process: an object of libfixy, and never a value in a "
     "signature"},
    {^^::fixy::concurrent::CpuClaims,
     "the table of the CPUs that the pinned stages, spin threads and pool workers hold: an object of libfixy, and "
     "never a value in a signature"},
    {^^::fixy::concurrent::CpuSetClaim,
     "the owner of a set of claimed CPUs, such as the cores of a pool or of a spin thread: it gives them back at "
     "its end, and it is never a value in a kernel signature"},
    {^^::fixy::concurrent::StageCpuClaim,
     "the owner of the CPUs of the stages of one pipeline run: a local of the run, which its end gives back, and "
     "never a value in a signature"},
    {^^::fixy::concurrent::stage_thread,
     "the brand of the thread of a stage: a thread source names it, it holds no value, and it is never a value"},
    {^^::fixy::concurrent::CellNames,
     "the names of the cells that a stage waits on: the door of a loop reads them at compile time, and the list is "
     "never a value"},
    {^^::fixy::concurrent::NodeCpus,
     "the CPUs of the nodes of some threads: a plain value that the placement of the stages reads, and it makes no "
     "claim"},
    {^^::fixy::concurrent::StageMasks,
     "the two CPU masks of the thread of a stage: a plain value that the start of the thread reads, and it makes no "
     "claim"},
    {^^::fixy::concurrent::StarterPlace,
     "the CPUs of a thread that starts others, and the CPU where it runs: a plain value that the plan of their places "
     "reads, and it makes no claim"},
    {^^::fixy::concurrent::keeps_cpus_of_starter,
     "the annotation of a stage body that states the place of its thread: it holds a reason and makes no claim"},
    {^^::fixy::concurrent::NearItsFeeder, "a place of the thread of a stage: a tag of a type, which holds no value"},
    {^^::fixy::concurrent::OnTheCpusOfItsStarter,
     "a place of the thread of a stage: a tag of a type, which holds no value"},
    {^^::fixy::concurrent::StagePack, kGraphShape},
    {^^::fixy::concurrent::EdgePack, kGraphShape},
    {^^::fixy::concurrent::StageEdge, kGraphShape},
    {^^::fixy::concurrent::StageGraph, kGraphShape},
    {^^::fixy::concurrent::StageGraphCheck,
     "the record of the check of a stage graph: a constant evaluation computes it, it is the argument of the concept "
     "that a refusal prints, and it is never a value in a signature"},
    {^^::fixy::concurrent::LoopCell,
     "a cell of a loop that is no channel: the door of the loop reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::SendsOn,
     "an end of a process of a loop: the door of the loop reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::ReceivesOn,
     "an end of a process of a loop: the door of the loop reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::InputsOf,
     "an end of a process of a loop: the door of the loop reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::OutputsOf,
     "an end of a process of a loop: the door of the loop reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::StageEdges,
     "an end of a process of a loop: the door of the loop reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::WritesLock,
     "an end of a process of a loop: the door of the loop reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::ReadsLock,
     "an end of a process of a loop: the door of the loop reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::LoopProcess,
     "a process of a loop and its ends: the door of the loop reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::StageLoop,
     "the type-level shape of a loop of processes: its door reads it at compile time, and it is never a value"},
    {^^::fixy::concurrent::is_stage_inline_safe, kMetafunction},
    {^^::fixy::concurrent::ProducerRoster,
     "the count of the live producer handles of one channel and the end of its stream: a member of the channel that "
     "folds, and never a value in a signature"},

    {^^::fixy::channels::end_for, kMetafunction},
    {^^::fixy::channels::bridged_pole_protocols, kMetafunction},
    {^^::fixy::channels::swmr_session::swmr_pole_protocols, kMetafunction},
    {^^::fixy::channels::log_pole_protocols, kMetafunction},
    {^^::fixy::channels::Endpoint,
     "a builder that binds a channel handle to a context once: a stage mint or a session mint consumes it, the "
     "stage or the session handle that comes out folds, and an endpoint is never a template argument of a kernel "
     "signature"},
    {^^::fixy::channels::EndpointPack,
     "a list of endpoint types that the stage gate reads at compile time: it has no member, and it is never a value"},
    {^^::fixy::channels::EndpointDoor,
     "the door of the endpoint mint: it has static members only, no object of it exists, and it is never a value"},

    {^^::fixy::handle::Once, kDescriptor},
    {^^::fixy::handle::OneShotFlag, kDescriptor},
    {^^::fixy::handle::PublishCommitCell,
     "a publication counter: its Tag names one pipeline and its WriteAuth one stage, it holds a count and not a "
     "value, and it is never a template argument of a kernel signature"},
    {^^::fixy::handle::ProofCell,
     "a cell of the state of one thread: its Proof names the owner thread, it does not copy and does not move, and "
     "it is never a template argument of a kernel signature"},

    {^^::fixy::io::IoUringRing, kDescriptor},
    {^^::fixy::io::RingShape,
     "the facts of a ring that its type holds: a value of the compile time, never a value in a kernel signature"},
    {^^::fixy::io::RingLayout, kPayload},
    {^^::fixy::io::ShortTransfer, kPayload},
    {^^::fixy::io::RingMaps, kDescriptor},
    {^^::fixy::io::IoRingDoor, kDescriptorDoor},
    {^^::fixy::io::RingQueueDoor, kDescriptorDoor},
    {^^::fixy::os::Handle, kDescriptor},
    {^^::fixy::os::HandleRef, kDescriptor},
    {^^::fixy::os::HandleInTransit, kDescriptor},
    {^^::fixy::os::UnsharedHandle, kDescriptor},
    {^^::fixy::os::TransitKey, kPasskey},
    {^^::fixy::os::whole_handle,
     "the part of a transit that names a Handle as its owner: it is empty, and it is never a value"},
    {^^::fixy::os::message_socket,
     "the annotation of the tag of a socket kind that keeps one message for each call: it is empty and is never a "
     "value in a signature"},
    {^^::fixy::os::DuplicateDoor, kDescriptorDoor},
    {^^::fixy::os::Args, "the arguments of main: a view of argv, which carries no claim to fold"},
    {^^::fixy::os::ArgsCursor, "the cursor of the arguments of main, which carries no claim to fold"},
    {^^::fixy::os::Library, kDescriptor},
    {^^::fixy::os::LibraryFunction,
     "a function of a loaded library: the address of a function of a foreign library, which carries no claim to "
     "fold, and it is never a template argument of a kernel signature"},
    {^^::fixy::os::LoaderDiagnostic, kPayload},
    {^^::fixy::pages::PageRange,
     "a range of the pages of an owner: an address word and a count that only the page doors give to the kernel, "
     "which carries no claim to fold, and it is never a template argument of a kernel signature"},
    {^^::fixy::pages::PageRangeSlot,
     "a slot of one page range and its label that a table of the process holds: process state, never a value in a "
     "kernel signature"},
    {^^::fixy::pages::PageRangeReading,
     "the range and the label of one fill of a slot of a page range, which carries no claim to fold, and it is never "
     "a template argument of a kernel signature"},
    {^^::fixy::pages::ThpModeOfText,
     "the validator of the text of the THP mode: it has a static check only, no object of it exists, and it is "
     "never a value"},
    {^^::fixy::pages::ThpDefragOfText,
     "the validator of the text of the compaction setting of the THP: it has a static check only, no object of it "
     "exists, and it is never a value"},
    {^^::fixy::pages::HostPurgerClaim,
     "the claim of the one purger of the host: a number in its purger, never a value in a kernel signature"},
    {^^::fixy::pages::HostChunkPurger,
     "the one purger of the host source of the process: a pinned owner of a claim in a Box, and it is never a "
     "template argument of a kernel signature"},
    {^^::fixy::pages::MemoryHelperCounts, kPayload},
    {^^::fixy::pages::MemoryHelperThread,
     "the state and the thread handles of the memory helper: process state, never a value in a kernel signature"},
    {^^::fixy::pages::StepAnswer, kPayload},
    {^^::fixy::pages::ReturnBudget,
     "the budget of the memory helper: process state in its cell, never a value in a kernel signature"},
    {^^::fixy::pages::TurnPace,
     "the count of the idle turns of the memory helper: a local value of its thread, never a value in a kernel "
     "signature"},
    {^^::fixy::net::ForeignSocketRef, kDescriptor},
    {^^::fixy::net::SocketIdentityTag,
     "the tag of the identity of a socket: an incomplete class that an Id names, and never a value"},
    {^^::fixy::fs::FileDoor, kDescriptorDoor},
    {^^::fixy::fs::DescriptorStamp, kDescriptor},
    {^^::fixy::fs::OpenedDescriptor, kDescriptor},
    {^^::fixy::fs::TemporaryDirectory, kDescriptor},
    {^^::fixy::fs::TemporaryDirectoryDoor, kDescriptorDoor},
    {^^::fixy::fs::SweepReport, kPayload},
    {^^::fixy::fs::FinalPath,
     "the directory part and the final name of an absolute path: two parts that the split gives, and the "
     "directory part keeps the claim of its own tag"},
    {^^::fixy::fs::WriteFaultScope,
     "the scope of the write fault of a test: it holds nothing, its end ends the fault of its thread, and it is "
     "never a value in a signature"},
    {^^::fixy::fs::RenameFaultScope,
     "the scope of the rename fault of a test: it holds nothing, its end ends the fault of its thread, and it is "
     "never a value in a signature"},
    {^^::fixy::fs::SyncFaultScope,
     "the scope of the sync fault of a test: it holds nothing, its end ends the fault of its thread, and it is "
     "never a value in a signature"},
    {^^::fixy::fs::RightsFaultScope,
     "the scope of the rights fault of a test: it holds nothing, its end ends the fault of its thread, and it is "
     "never a value in a signature"},
    {^^::fixy::fs::PlainFileSystemScope,
     "the scope of the plain file system of a test: it holds nothing, its end ends the one of its thread, and it is "
     "never a value in a signature"},
    {^^::fixy::fs::DurableFile, kDescriptor},
    {^^::fixy::fs::DurableFault, kPayload},
    {^^::fixy::fs::DurableLog, kDescriptor},
    {^^::fixy::fs::DirectoryLock, kDescriptor},
    {^^::fixy::fs::DirectoryLockFault, kPayload},
    {^^::fixy::fs::DirectoryLockFaultScope,
     "the scope of the lock fault of a test: it holds nothing, its end ends the fault of its thread, and it is "
     "never a value in a signature"},
    {^^::fixy::fs::FramedLog, kDescriptor},
    {^^::fixy::fs::FramesRead, kPayload},
    {^^::fixy::fs::FramesPastDamage, kPayload},
    {^^::fixy::fs::SetAsideLog, kPayload},
    {^^::fixy::fs::LogDamage, kPayload},
    {^^::fixy::fs::LogAsideFault, kPayload},
    {^^::fixy::fs::FileIdentity, kPayload},
    {^^::fixy::fs::FileStatus, kPayload},
    {^^::fixy::fs::LinkKeys,
     "the key of the link of a file with no name, the tags of its fallback from a context, and the borrow of the "
     "proc root that the fallback links beneath: the commit of a durable file reads it once, and it is never a "
     "template argument of a kernel signature"},
    {^^::fixy::fs::ProcRoot, kDescriptor},
    {^^::fixy::fs::ProcRootRef, kDescriptor},
    {^^::fixy::fs::RootDoor, kDescriptorDoor},
    {^^::fixy::fs::RootKey,
     "the key of one root of one plan: the slot and the plan of the root, which a door of the set reads, and it is "
     "never a template argument of a kernel signature"},
    {^^::fixy::fs::PlannedRoot,
     "one root of a plan: its path and the word of its rights, which the mint of a set opens, and it is never a value "
     "in a kernel signature"},
    {^^::fixy::fs::RootPlan,
     "the roots that a set holds after its host roots: the mint of a set reads it once, and it is never a value in a "
     "kernel signature"},
    {^^::fixy::fs::RootedPath,
     "a path of a caller beneath one root of a set: a borrow of the set, the slot of the root and the part beneath "
     "it, which an open reads, and it is never a template argument of a kernel signature"},
    {^^::fixy::numa::RefusedPlacement,
     "the refusal of a placement or of a policy: the error and the region that the mint gives back, the error of the "
     "result of a call and never a kernel signature argument"},
    {^^::fixy::numa::PageNodeCensus, kPayload},
    {^^::fixy::numa::NodeAllocationCounters, kPayload},
    {^^::fixy::numa::NumaQueryError, kPayload},
    {^^::fixy::numa::ThreadMemoryPolicy, kPayload},
    {^^::fixy::numa::RangeMemoryPolicy, kPayload},
    {^^::fixy::numa::RangePolicyRefusal, kPayload},
    {^^::fixy::net::SocketDoor, kDescriptorDoor},
    {^^::fixy::net::StreamReadHalf, kDescriptor},
    {^^::fixy::net::StreamWriteHalf, kDescriptor},
    {^^::fixy::net::StreamReadEnded,
     "the token of the end of a read half: it is empty, only the half makes one, and it is never a value in a kernel "
     "signature"},
    {^^::fixy::net::StreamWriteEnded,
     "the token of the end of a write half: it is empty, only the half makes one, and it is never a value in a "
     "kernel signature"},
    {^^::fixy::net::stream_read_part,
     "the part of a transit that names a read half as its owner: it is empty, and it is never a value"},
    {^^::fixy::net::stream_write_part,
     "the part of a transit that names a write half as its owner: it is empty, and it is never a value"},
    {^^::fixy::net::StreamHalvesRefused, kPayload},
    {^^::fixy::net::NoTimestampMessage, kPayload},
    {^^::fixy::net::ShortTimestampMessage, kPayload},
    {^^::fixy::net::ReceiveStamps, kPayload},
    {^^::fixy::net::TimestampedReceive, kPayload},
    {^^::fixy::perf::PerfEventDoor, kDescriptorDoor},
    {^^::fixy::perf::Event, kPayload},
    {^^::fixy::perf::PartialCount, kPayload},
    {^^::fixy::perf::TimedCount, kPayload},
    {^^::fixy::perf::PmuTypeTag, "the tag of the id of a PMU type: it holds no value and makes no claim"},
    {^^::fixy::perf::EventConfigTag,
     "the tag of the id of the config of an event: it holds no value and makes no claim"},
    {^^::fixy::perf::TracepointTag, "the tag of the id of a tracepoint: it holds no value and makes no claim"},
    {^^::fixy::perf::Task, kPayload},
    {^^::fixy::bpf::BpfDoor, kDescriptorDoor},
    {^^::fixy::bpf::MakeDoor_, kDescriptorDoor},
    {^^::fixy::bpf::UntypedEntry,
     "the entry type of a map of bytes: it holds no value, and only names the kind of the map"},
    {^^::fixy::bpf::LoadRefusal, kPayload},
    {^^::fixy::bpf::MapTypeIds, kPayload},
    {^^::fixy::bpf::MapShape, kPayload},
    {^^::fixy::bpf::UntypedMapShape, kPayload},
    {^^::fixy::bpf::UntypedMap, kDescriptor},
    {^^::fixy::bpf::Instruction, kPayload},
    {^^::fixy::bpf::InstructionPair, kPayload},
    {^^::fixy::bpf::ProgramMapTag,
     "the tag of the index of a map in the maps of a program: it holds no value and makes no claim"},
    {^^::fixy::bpf::ProgramMaps, kPayload},
    {^^::fixy::bpf::ProgramRecords, kPayload},
    {^^::fixy::bpf::ProgramShape, kPayload},
    {^^::fixy::bpf::RunResult, kPayload},
    {^^::fixy::bpf::TracedFunction, kPayload},
    {^^::fixy::bpf::TracedFunctionType, kPayload},
    {^^::fixy::bpf::ProgramRuns, kPayload},
    {^^::fixy::time::PtpDeviceDoor, kDescriptorDoor},
    {^^::fixy::time::PtpClockCaps, kPayload},
    {^^::fixy::fp::CanonicalizeRecipeSpec, kPayload},
    {^^::fixy::fp::ReduceResult, kPayload},

    {^^::fixy::concurrent::EventCount, kDescriptor},
    {^^::fixy::concurrent::EventCountRow, kDescriptor},
    {^^::fixy::concurrent::GroupEventCount, kDescriptor},
    {^^::fixy::concurrent::AsymmetricFence, kDescriptor},
    {^^::fixy::concurrent::BriefDeadline,
     "the end of one park as a time of the clock: only a read of the clock makes one, and it is never a template "
     "argument of a kernel signature"},
    {^^::fixy::concurrent::ParkSeed, kDescriptor},
    {^^::fixy::concurrent::WordParker, kDescriptor},
    {^^::fixy::concurrent::ParkWord, kDescriptor},
    {^^::fixy::concurrent::EventWait,
     "the entry of one waiter in an event count: it lives in one frame, its destructor leaves the count, and it is "
     "never a template argument of a kernel signature"},
    {^^::fixy::concurrent::SpinFor,
     "a wait policy: a tag that names the time that a consumer spins before its park, and it is never a value"},
    {^^::fixy::concurrent::DefaultSpin,
     "a wait policy: a tag that names the spin time of the process, and it is never a value"},
    {^^::fixy::concurrent::SequenceCells,
     "the cells of a bounded queue with a turn word in each cell: a part of a ring, whose own row folds the claims, "
     "and it is never a template argument of a kernel signature"},
    {^^::fixy::concurrent::CellTicketTag,
     "the tag of the id of a ticket of the cells of a queue: it holds no value and makes no claim"},
    {^^::fixy::concurrent::SpscProducerRole,
     "the role of the proof of the one producer of an SPSC ring: a tag that names a side, and it is never a value"},
    {^^::fixy::concurrent::SpscConsumerRole,
     "the role of the proof of the one consumer of an SPSC ring: a tag that names a side, and it is never a value"},
    {^^::fixy::concurrent::BroadcastProducerRole,
     "the role of the proof of the one producer of a broadcast ring: a tag that names a side, and it is never a value"},
    {^^::fixy::concurrent::BroadcastConsumerRole,
     "the role of the proof of a consumer of a broadcast ring: a tag that names a side, and it is never a value"},
    {^^::fixy::concurrent::StreamCount,
     "the word that one side of a ring publishes: a part of the ring, whose own row folds the claims, and it is never "
     "a template argument of a kernel signature"},
    {^^::fixy::concurrent::MpscConsumerRole,
     "the role of the proof of the one consumer of an MPSC ring: a tag that names a side, and it is never a value"},
    {^^::fixy::concurrent::item_stream,
     "the annotation of the tag of a wire that carries a stream, read at compile time, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::WireRow,
     "a block of wires that one thread goes through: an owner that holds each wire in place, whose own row folds the "
     "claims, and it is never a value in a kernel signature"},
    {^^::fixy::concurrent::SingleWire,
     "the argument of the constructor of a wire of turns: an empty tag that an array does not give, and it is never a "
     "value in a kernel signature"},
    {^^::fixy::concurrent::TurnAskerRole,
     "the role of the proof of the asker of a wire of turns: a tag that names a side, and it is never a value"},
    {^^::fixy::concurrent::TurnAnswererRole,
     "the role of the proof of the answerer of a wire of turns: a tag that names a side, and it is never a value"},
    {^^::foundation::SoleWriterProof, kPasskey},
    {^^::foundation::EndProof,
     "the proof that a right ended at its consumer: an empty value whose type a door reads as the result of its body, "
     "and it is never a value in a kernel signature"},
    {^^::fixy::spin::UnwitnessedSpinLock, kDescriptor},
    {^^::fixy::spin::UnwitnessedBlockingLock, kDescriptor},
    {^^::fixy::spin::LockHold, "the hold of a bare lock that a gate door took: it lives in one scope of the door, "
                               "gives the lock back at its end, and is never a value in a signature"},
    {^^::fixy::spin::StartOrEndOwner, "the mark of a tag whose lock has the door with no context: a tag names it at "
                                      "compile time, and it is never a value"},
    {^^::fixy::SharedLocked, "a shared lock that owns its data: it lends the data only to a body, and it is never a "
                             "value in a signature"},
    {^^::fixy::SharedLockEndKey, kPasskey},
    {^^::fixy::TrustedRefinementKey, kPasskey},
    {^^::fixy::TrustedRefinementKeyGrant,
     "the grant of the key of the trusted mints: each specialization has a static member only, no object of it "
     "exists, and it is never a value"},
    {^^::fixy::DetSafeKey, kPasskey},
    {^^::fixy::AllocClassKey, kPasskey},
    {^^::fixy::DetSafeKeyGrant,
     "the grant of the key of a DetSafe band: each specialization has a static member only, no object of it "
     "exists, and it is never a value"},
    {^^::fixy::AllocClassKeyGrant,
     "the grant of the key of an AllocClass band: each specialization has a static member only, no object of it "
     "exists, and it is never a value"},
    {^^::fixy::WaitKey, kPasskey},
    {^^::fixy::OpaqueLifetimeKey, kPasskey},
    {^^::fixy::PageBackingKey, kPasskey},
    {^^::fixy::PageBackingKeyDoor,
     "the door to the key of a band of huge pages: it has a static member only, no object of it exists, and it is "
     "never a value"},
    {^^::fixy::concurrent::HugeSpan,
     "a span of huge pages that a census admitted: an owner of a mapping that moves to the thread that takes it, and "
     "the band of its backing carries its claim"},
    {^^::fixy::concurrent::HugeSpanDoor,
     "the door that builds a span of huge pages: it has a static member only, no object of it exists, and it is "
     "never a value"},
    {^^::fixy::concurrent::SourceKey, kPasskey},
    {^^::fixy::concurrent::KernelHugePageSource,
     "the source of spans of a broker that books through the kernel: it holds only the borrow of a root set, it lives "
     "in its broker, and it is never a value in a signature"},
    {^^::fixy::concurrent::StashRole,
     "the role of the proof of the one filler of a stash: a tag that names a side, and it is never a value"},
    {^^::fixy::concurrent::StashFiller,
     "the door to the proof of the filler of a stash: it has a static member only, no object of it exists, and it "
     "is never a value"},
    {^^::fixy::concurrent::StashCells,
     "the cells of the stash of a broker: a part of the broker, whose spans carry their own bands, and it is never a "
     "template argument of a kernel signature"},
    {^^::fixy::concurrent::DemandLease,
     "the standing demand of a taker: a count on a cell of its broker, and it makes no claim that a grade carries"},
    {^^::fixy::concurrent::HugePageBrokerTag,
     "the tag of the singleton claim of the broker of huge pages: it holds no value and makes no claim"},
    {^^::fixy::concurrent::BrokerThread,
     "the brand of the thread of the broker of huge pages: it names a thread, and it is never a value"},
    {^^::fixy::concurrent::HugePageBroker,
     "the one broker of huge pages of the process: a pinned owner of a thread in a Box, and it is never a template "
     "argument of a kernel signature"},
    {^^::fixy::concurrent::RetryState,
     "the refused rounds of a broker and the delay of its next try: a reading for a test, and it makes no claim that "
     "a grade carries"},
    {^^::fixy::BandDoor, "the door of the bands and of RecipeSpec: it has a static member only, no object of it "
                         "exists, and it is never a value"},
    {^^::fixy::LockedMmap, "a shared lock that owns a mapping: it lends the mapping only to a body, and it is never a "
                           "value in a signature"},
    {^^::fixy::time::ClockReader, kFactory},
    {^^::fixy::time::TscReader, kFactory},
    {^^::fixy::time::PtpClockReader, kFactory},
    {^^::fixy::time::BoundedSleeper, kFactory},
    {^^::fixy::time::SpinDeadline,
     "the end of one spin as a value of the counter: it gives only has_passed(), it makes no claim, and it is never a "
     "template argument of a kernel signature"},
    {^^::fixy::time::ClockWaitKeys,
     "the keys of the read of the clock and of the sleep of a wait: it holds no value, and it is never a template "
     "argument of a kernel signature"},
    {^^::fixy::sched::SchedProofDoor,
     "a door of the scheduling proof mints: it has static members only, no object of it exists, and it is never a "
     "value"},
    {^^::fixy::sched::PriorAffinityDoor,
     "the door of a prior affinity mask: it has static members only, no object of it exists, and it is never a "
     "value"},
    {^^::fixy::sched::HeldAffinity,
     "a pin that lasts as long as a scope: its end gives the thread its mask back, it is bound to that thread, and it "
     "is never a value in a kernel signature"},
    {^^::fixy::sched::PriorAffinity,
     "the mask that one pin replaced: it holds the authority to undo that pin on its thread, and it is never a value "
     "in a kernel signature"},
    {^^::fixy::GrantKey,
     "the proof that a grant set holds one system call: it holds no value, and it is never a template argument of a "
     "kernel signature"},
    {^^::fixy::GrantKeySet,
     "the keys of some system calls, each one from a mint: it holds no value, and it is never a template argument of "
     "a kernel signature"},
    {^^::fixy::GrantSet,
     "the statement of a Pack as a grant set of a module: it holds no value, and it is never a template argument of a "
     "kernel signature"},
    {^^::fixy::topology::NumaDistanceTag, "the tag of the id of a NUMA distance: it holds no value and makes no claim"},
    {^^::fixy::topology::CoreSlotTag, "the tag of the slot of a core: it holds no value and makes no claim"},
    {^^::fixy::topology::L3SlotTag, "the tag of the slot of an L3 group: it holds no value and makes no claim"},
    {^^::fixy::topology::PackageSlotTag, "the tag of the slot of a package: it holds no value and makes no claim"},
    {^^::fixy::topology::CpuPastCapacity,
     "the refusal of a CPU list past the capacity of a mask: a plain value that makes no claim"},
    {^^::fixy::topology::CpuFacts,
     "the facts of one CPU of the map of a topology: a plain value that makes no claim and is never a template "
     "argument of a kernel signature"},
    {^^::fixy::topology::CacheLevelTag, "the tag of the level of a cache: it holds no value and makes no claim"},
    {^^::fixy::topology::DieSlotTag, "the tag of the slot of a die: it holds no value and makes no claim"},
    {^^::fixy::topology::CpuCapacityTag, "the tag of the capacity of a CPU: it holds no value and makes no claim"},
    {^^::fixy::topology::PreferredRankTag,
     "the tag of the preferred rank of a core: it holds no value and makes no claim"},
    {^^::fixy::topology::CacheGroup,
     "one cache of the map of a topology: a plain value that makes no claim and is never a template argument of a "
     "kernel signature"},
    {^^::fixy::topology::CpuTraits,
     "the traits of one CPU of the map of a topology: a plain value that makes no claim and is never a template "
     "argument of a kernel signature"},
    {^^::fixy::topology::CoreTraits,
     "the traits of the online CPUs of a topology, from a load of their own: a description of the host that makes no "
     "claim and is never a template argument of a kernel signature"},
    {^^::fixy::topology::NanosecondsTag, "the tag of a latency in nanoseconds: it holds no value and makes no claim"},
    {^^::fixy::topology::MegabytesPerSecondTag,
     "the tag of a bandwidth in megabytes per second: it holds no value and makes no claim"},
    {^^::fixy::topology::MegahertzTag, "the tag of a clock in megahertz: it holds no value and makes no claim"},
    {^^::fixy::topology::ProfileGroupTag, "the tag of a group of a host profile: it holds no value and makes no claim"},
    {^^::fixy::topology::StreamThreadsTag,
     "the tag of a count of the threads of a bandwidth: it holds no value and makes no claim"},
    {^^::fixy::topology::BytesPerKilocycleTag,
     "the tag of a rate in bytes for each 1000 cycles of a core: it holds no value and makes no claim"},
    {^^::fixy::topology::MillicyclesTag,
     "the tag of a latency in thousandths of a cycle of a core: it holds no value and makes no claim"},
    {^^::fixy::topology::HostLoadTag,
     "the tag of a share of the CPU time of a host in thousandths: it holds no value and makes no claim"},
    {^^::fixy::topology::RateLadder,
     "the rate of one core for one access pattern at each working set of a power of two, and the count of its "
     "points: a plain value that makes no claim"},
    {^^::fixy::topology::StreamBandwidth,
     "the bandwidth of five streams of a host profile and the count of its threads: a plain value that makes no "
     "claim"},
    {^^::fixy::topology::HostIdentity,
     "the identity of the host of a profile: a plain value that makes no claim and is never a template argument of "
     "a kernel signature"},
    {^^::fixy::topology::LevelTrust,
     "the confidence of the machine model in each level of the topology: a plain value that makes no claim and "
     "changes no result bit"},
    {^^::fixy::topology::MeasuredTrust,
     "a measured trust and the CPUs that it covered: a plain value that makes no claim and changes no result bit"},
    {^^::fixy::topology::HostTrust,
     "the trust of each core of a host, measured or declared: a plain value that makes no claim and changes no "
     "result bit"},
    {^^::fixy::topology::HostProfile,
     "the measures of one host, read by placement and never a value in a kernel signature"},
    {^^::fixy::topology::CoRunSpeedTag,
     "the tag of the speed of a loop beside a second loop: it holds no value and makes no claim"},
    {^^::fixy::topology::SiblingMeasure,
     "the measure of one SMT pair of a calibration: a plain value that makes no claim and changes no result bit"},
    {^^::fixy::topology::Victim, "a victim of a walk of a steal order: a plain value that makes no claim"},
    {^^::fixy::topology::RingVictim,
     "a victim of a walk of the rings of a steal order: a plain value that makes no claim"},
    {^^::fixy::topology::StealRings,
     "the ranges of the rings of one worker of a steal order: a plain value that makes no claim"},
    {^^::fixy::topology::StealOrder,
     "the order of the victims of the workers of a pool, read by the pool and never a value in a kernel signature"},
    {^^::fixy::concurrent::SleepRoster,
     "the sleep and the wake of the workers of a pool: an owner that the pool holds in place, never a value in a "
     "kernel signature"},
    {^^::fixy::concurrent::WorkerPlace,
     "the L3 group and the node of a worker of a roster: a plain value that makes no claim"},
    {^^::fixy::concurrent::RosterCounts, "a snapshot of the counts of a roster: a plain value that makes no claim"},
    {^^::fixy::concurrent::RosterWorkerTag, "the tag of the index of a worker of a roster: it holds no value"},
    {^^::fixy::concurrent::PostedJobsTag, "the tag of the count of the jobs of a post of a roster: it holds no value"},
    {^^::fixy::concurrent::PlaceGroupTag, "the tag of the group of a worker place: it holds no value"},
    {^^::fixy::concurrent::PlaceNodeTag, "the tag of the node of a worker place: it holds no value"},
    {^^::fixy::concurrent::PairLatch,
     "a latch of one opener and one waiter: a word that two threads share, never a value in a kernel signature"},
    {^^::fixy::concurrent::ErasedJob,
     "the erased half of a join that a thief runs: a borrow of a frame of the joiner, a value of a slot of the pool "
     "and never a kernel signature argument"},
    {^^::fixy::concurrent::JobSlot, "the slot of one erased job in a frame of a pool, never a value"},
    {^^::fixy::concurrent::JoinHalf,
     "the second half of a join with the place of its value, in the frame of the join, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::TaskScope,
     "the cancel word of a loop of a pool, which a caller holds in place, never a value in a kernel signature"},
    {^^::fixy::concurrent::GrainFailure, "a failed grain and its error: a plain value that makes no claim"},
    {^^::fixy::concurrent::LowestFailure,
     "the word of the lowest failed grain, in the frame of a loop, never a value in a kernel signature"},
    {^^::fixy::concurrent::FramePublisher, "the role of the proof of the publisher of a frame: it holds no value"},
    {^^::fixy::concurrent::FrameThief, "the role of the proof of the thief of a frame: it holds no value"},
    {^^::fixy::concurrent::FrameWaiter, "the role of the proof of the waiter of a frame: it holds no value"},
    {^^::fixy::concurrent::JobFrame, "the frame of one depth of one worker of a pool, never a value"},
    {^^::fixy::concurrent::SharedJobSlot, "the slot of the erased job of one grain loop of a pool, never a value"},
    {^^::fixy::concurrent::GrainSpan, "the grains of one take of a range: a plain value that makes no claim"},
    {^^::fixy::concurrent::RangeFront, "the tag of the front field of the word of a range: it holds no value"},
    {^^::fixy::concurrent::RangeBack, "the tag of the back field of the word of a range: it holds no value"},
    {^^::fixy::concurrent::RangeWord,
     "the grains of one range of a call that no member took: a word that the members of a call share, never a "
     "value in a kernel signature"},
    {^^::fixy::concurrent::RangeCall,
     "one call with its body and the words of its ranges, in the frame of its caller, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::TicketCaller, "the tag of the caller field of a ticket: it holds no value"},
    {^^::fixy::concurrent::TicketDepth, "the tag of the depth field of a ticket: it holds no value"},
    {^^::fixy::concurrent::TicketRange, "the tag of the range field of a ticket: it holds no value"},
    {^^::fixy::concurrent::TicketHeld, "the tag of the held field of a ticket: it holds no value"},
    {^^::fixy::concurrent::Ticket,
     "one range of the call of one member of a pool, which a mailbox carries, never a value in a kernel signature"},
    {^^::fixy::concurrent::Mailbox,
     "the one ticket that a member of a pool holds: a word that the members share, never a value"},
    {^^::fixy::concurrent::RangeArg,
     "the worker and the range that a member gives the job of a call, a borrow for one call, never a value"},
    {^^::fixy::concurrent::CallOpener, "the role of the proof of the opener of a call: it holds no value"},
    {^^::fixy::concurrent::RangeSlot, "the slot of the call of one depth of one member of a pool, never a value"},
    {^^::fixy::concurrent::RangeCountTag, "the tag of the count of the ranges of a call: it holds no value"},
    {^^::fixy::concurrent::CallShape,
     "the most ranges of a call and the order of its members: a plain value that makes no claim"},
    {^^::fixy::concurrent::PoolWorker,
     "the worker of one thread of a pool, which a body borrows for one call, never a kernel signature argument"},
    {^^::fixy::concurrent::WorkerPool,
     "the pool that run_worker_pool or a host holds in place, never a value in a kernel signature"},
    {^^::fixy::concurrent::TreeBarrier,
     "a barrier of the threads of a step: an owner that its participants hold in place, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::CentralBarrier,
     "a barrier of the threads of a step: an owner that its participants hold in place, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::BarrierSeat,
     "the right of one participant to arrive at a barrier, which its thread holds, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::CompletionCell,
     "the cell of one request that runs outside: an owner that its rights hold in place, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::CompletionSource,
     "the right to start the one request of a cell, which its thread holds, never a value in a kernel signature"},
    {^^::fixy::concurrent::CompletionFiller,
     "the right to say that a request ended, which the side that learns of the end holds, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::RequestEnd,
     "the right to read the end of a request, a part of its completion, never a value in a kernel signature"},
    {^^::fixy::concurrent::RequestCompletion,
     "the right to the end of a request with the buffers that the request uses, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::FillerPlace,
     "the place of the filler of one request, which its holder keeps in place, never a value in a kernel signature"},
    {^^::fixy::concurrent::RingRequests,
     "the requests of one ring in one scope, which the thread of the ring holds in place, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::RingRequest,
     "the right to the end of one request of a ring with its buffer, never a value in a kernel signature"},
    {^^::fixy::concurrent::LatchArrival,
     "the right of one slot to arrive at a latch, which its thread holds, never a value in a kernel signature"},
    {^^::fixy::concurrent::CountLatch,
     "a latch of a join: an owner that its arrivals and its waiter hold in place, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::Phaser,
     "a barrier of phases: an owner that its parties hold in place, never a value in a kernel signature"},
    {^^::fixy::concurrent::BarrierSlotTag, "the tag of the slot of a barrier, a latch or a phaser: it holds no value"},
    {^^::fixy::concurrent::MintedLaneTag, "the tag of the index of a lane of a lane block: it holds no value"},
    {^^::fixy::concurrent::BroadcastOf,
     "the shape of a broadcast channel, a list of arguments of its mint: it is no value"},
    {^^::fixy::concurrent::ChunksOf, "the shape of a loop of chunks, a list of arguments of its mint: it is no value"},
    {^^::fixy::concurrent::ContentSink,
     "the sink of one content of a loop of chunks: it lives in the frame of its door, and it is never a value in a "
     "kernel signature"},
    {^^::fixy::concurrent::Chunk,
     "one chunk of a ring of chunks: a part of the ring, whose own row folds the claims, and it is never a template "
     "argument of a kernel signature"},
    {^^::fixy::concurrent::ChunkHeader,
     "the header of a chunk of a ring: a part of the chunk, and it is never a template argument of a kernel signature"},
    {^^::fixy::concurrent::CachePlace,
     "the L3 group of one side of a ring of chunks at one moment: it changes no value, and it is never a template "
     "argument of a kernel signature"},
    {^^::fixy::concurrent::ChunkWriterRole,
     "the role of the proof of the one writer of a ring of chunks: a tag that names a side, and it is never a value"},
    {^^::fixy::concurrent::ChunkReaderRole,
     "the role of the proof of the one reader of a ring of chunks: a tag that names a side, and it is never a value"},
    {^^::fixy::concurrent::ContentGoesOn, "the answer of a read inside of a content: an empty class with no claim"},
    {^^::fixy::concurrent::ContentWhole,
     "the answer of a read at the end of a whole content: an empty class with no claim"},
    {^^::fixy::concurrent::ContentCut,
     "the answer of a read at the end of a content that its writer left: an empty class with no claim"},
    {^^::fixy::concurrent::ContentPassed,
     "the answer of a content that the loop of chunks holds: an empty class with no claim"},
    {^^::fixy::concurrent::MergeOf, "the shape of a merge channel, a list of arguments of its mint: it is no value"},
    {^^::fixy::concurrent::ParkedMergeOf,
     "the shape of a parked merge channel, a list of arguments of its mint: it is no value"},
    {^^::fixy::concurrent::Late,
     "the shape of a merge channel with a pool, a list of arguments of its mint: it is no value"},
    {^^::fixy::concurrent::JoinCount,
     "the two counts of the mint of a merge channel with a pool, which the constructor of the channel reads"},
    {^^::fixy::concurrent::Drained,
     "the answer of a receive at rest after the last item: an empty class with no claim"},
    {^^::fixy::concurrent::NoInnerPool,
     "the empty part of a pool whose channel holds no channel: an empty class with no claim"},
    {^^::fixy::concurrent::RingEmpty, "the answer of a receive that found no item: an empty class with no claim"},
    {^^::fixy::concurrent::ItemWaits, "the answer of a look that found an item: an empty class with no claim"},
    {^^::fixy::concurrent::StreamEnded, "the answer of a receive after the last item: an empty class with no claim"},
    {^^::fixy::concurrent::ItemTaken, "the answer of a send that the lane took: an empty class with no claim"},
    {^^::fixy::concurrent::LaneFull, "the answer of a send into a full lane: an empty class with no claim"},
    {^^::fixy::concurrent::ConsumerGone, "the answer of a send with no consumer left: an empty class with no claim"},
    {^^::fixy::concurrent::PoolCpus,
     "the CPUs of a pool and the CPU of its starter: a plain value that the plan of the workers reads, and it makes no "
     "claim"},
    {^^::fixy::concurrent::WorkerPlan,
     "the places and the steal order of the workers of a pool, which the pool reads, never a value in a kernel "
     "signature"},
    {^^::fixy::concurrent::HostPlan,
     "the plan of the workers of a pool with the CPUs of their threads, which the start of the pool reads, never a "
     "value in a kernel signature"},
    {^^::fixy::concurrent::SpreadSeat,
     "the seat of a worker in the order over the dies: a plain value that makes no claim"},
    {^^::fixy::concurrent::VictimWorker, "a victim of a walk of a worker plan: a plain value that makes no claim"},
    {^^::fixy::concurrent::WorkerCountTag, "the tag of the count of the workers of a plan: it holds no value"},
    {^^::fixy::concurrent::CallerSlotIdTag, "the tag of the index of a caller slot of a pool: it holds no value"},
    {^^::fixy::concurrent::SeatBrand, "the brand of the Ref of the pool that a seat holds: it holds no value"},
    {^^::fixy::concurrent::LeaseBrand, "the brand of the Ref of the merge ring that a lease holds: it holds no value"},
    {^^::fixy::concurrent::SeatKey, "the key of the constructor of a seat, which only the host builds, never a value"},
    {^^::fixy::concurrent::HostKey, "the key of the constructor of a host, which only its mint builds, never a value"},
    {^^::fixy::concurrent::PoolKey,
     "the key of the constructor of a pool, which only the host and the scoped run build, never a value"},
    {^^::fixy::concurrent::WorkerSeat,
     "the seat of one worker of a host, which owns the thread of the worker in place, never a value"},
    {^^::fixy::concurrent::RefusedSeats,
     "the error of the mint of a host: an error number and a count, never a value in a kernel signature"},
    {^^::fixy::concurrent::PoolHost, "the long-lived pool that a Box holds, never a value in a kernel signature"},
    {^^::fixy::session::witness::AtProtocol, kVocabulary},
    {^^::fixy::session::witness::UnderRow, kVocabulary},
};

inline constexpr Verdict kVerdict = run<kCensusNamespaces, kCarriers, kZeros>();

static_assert(kVerdict.roster > 0, "the reflected carrier roster is empty, so the census proves nothing");
static_assert(kVerdict.proven == kVerdict.roster,
              "a carrier in a censused namespace is unproven.  Either it folds to the zero slot that every bare "
              "payload shares, or it has no row in kCarriers or kZeros, or it has two.  Give the carrier a "
              "shape foundation/diag/RowHash.h reads and a witness in kCarriers, or, if it genuinely carries "
              "no row, a row in kZeros that says why.");
static_assert(kVerdict.stale == 0, "a row in kCarriers or kZeros names a type that is no longer in the census "
                                   "roster.  Remove the stale row.");

}  // namespace census
