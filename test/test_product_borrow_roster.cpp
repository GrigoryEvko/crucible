// Each product class that holds a borrow, found by reflection, against a
// roster of the forms that are permitted.
//
// A gate of the base runs only where a door is called.  A class definition
// calls no door, so no gate refuses a product class that holds a borrow.  This
// test reads each class of the namespace crucible by reflection and asks
// HoldsNoBorrow of foundation/core/Choice.h.  It compares each class that holds
// a borrow with kBorrowRoster below.  A row names the class, the set of the
// forms of its borrows and a reason that names each part.  A class that holds a
// borrow and has no row stops the build with its name and its first part that
// holds a borrow.  A row that names no such class stops the build too, so the
// roster keeps no row of a class that changed.
//
// The walk reads each class and each union of crucible, of each namespace in
// it and of each class in it, a private nested class too.  A class of the
// inline namespace of the SIMD level has the name with no such namespace, so a
// row holds in each configuration.  product_headers.h, which
// test/layer/CMakeLists.txt writes, includes each product header that compiles
// alone.  So a new header joins the walk with no edit here.  The walk fails
// closed: a class whose definition this unit cannot see stops the build,
// unless its row states the form unreadable and the cause.
//
// The forms of a row:
//   link_in_region     A link, a run or a parcel of one arena brand, whose
//                      target is in the same arena or in the owner that holds
//                      the link.
//   store_key          A handle of one slot of a store that owns the slot.
//   first_member_view  A view of a member that the class declares first.
//   static_texts       A text, a view or an address that names static storage.
//   stage_handle       A handle across stages, threads or objects.  The reason
//                      names the owner of its target.
//   frame_value        A scope, a token, a cursor or a proxy that one door
//                      makes for one body or one call.
//   call_value         An argument or a result of one call that borrows a
//                      buffer of its caller.
//   through_rows       A borrow that the class holds only through product
//                      classes with rows of their own.
//   open               A borrow with no permitted form yet.  The reason names
//                      the work that closes it by a text of its subject.
//   unreadable         A class that the walk cannot read.  The reason states
//                      where its definition is.
//
// The walk reads no class template, because a member of a template is known
// only for an instance.  These class templates hold a borrow.  The census of
// the containers of the base and this walk found them:
//   UncompiledRegionQueue<Stage>               Entry::region, a link of a region
//                                              of the region store
//   HeldRegions<Owner>                         the regions that the foreground
//                                              holds, and their atomic cells
//   TransactionLog<N, Owner, KeyBrand>         the regions of a transaction
//   BackgroundThread::Running<Scope>           the handle of a running pipeline
//   cntp::ConnectionPool<>::LeaseGuard<Ctx>    an Option of a Ref of its pool
//   observe::SdcDetector<>::CogSlot            a CogIdentity
//   observe::SyntheticProbeRunner<>::PeerSlot  a CogIdentity
//   perf::detail::BpfObject<>::HeldLink        a raw bpf_link pointer of libbpf
//   topology::CongestionTelemetryWorker<>::Slot  a CogIdentity
//   topology::detail::PhiAccrualDetector<>::Slot  a CogIdentity
//   topology::CompositeHealthScorer<>::Slot    a CogIdentity
//   topology::Pingmesh<>::PeerSlot             a CogIdentity
//   topology::DiscoverySnapshot<>              its DiscoveryNodeFact and
//                                              CogIdentity arrays
//
// The walk does not reach a class of vessel/, because its headers need
// PyTorch, or a class that only a source file defines.

#include "product_headers.h"

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/diag/RowMismatch.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>

// The text of the name of the inline namespace of the SIMD level.
#define CRUCIBLE_ROSTER_TEXT_OF_(word) #word
#define CRUCIBLE_ROSTER_TEXT_OF(word) CRUCIBLE_ROSTER_TEXT_OF_(word)

namespace {

enum class BorrowForm : std::uint8_t {
    link_in_region,
    store_key,
    first_member_view,
    static_texts,
    stage_handle,
    frame_value,
    call_value,
    through_rows,
    open,
    unreadable,
};

constexpr std::size_t kFormCount = 10;

using FormSet = ::fixy::BitSet<kFormCount, BorrowForm>;

constexpr ::fixy::FixedArray<BorrowForm, kFormCount> kForms{
    BorrowForm::link_in_region, BorrowForm::store_key,   BorrowForm::first_member_view, BorrowForm::static_texts,
    BorrowForm::stage_handle,   BorrowForm::frame_value, BorrowForm::call_value,        BorrowForm::through_rows,
    BorrowForm::open,           BorrowForm::unreadable,
};

// The set of the forms of one row.  The order of the forms has no meaning, so
// two calls with the same forms in two orders give one set.
template <std::same_as<BorrowForm>... Forms>
[[nodiscard]] consteval FormSet forms_of(Forms... each) {
    FormSet set{};
    (set.set(each), ...);
    return set;
}

struct RosterRow {
    ::fixy::TextView name{};
    FormSet forms{};
    ::fixy::TextView reason{};
};

constexpr std::size_t kRosterRows = 103;

using enum BorrowForm;

// Each product class that holds a borrow, and each product class that the walk
// cannot read.
constexpr ::fixy::FixedArray<RosterRow, kRosterRows> kBorrowRoster{
    // Links inside one region.
    RosterRow{"crucible::MemoryPlan", forms_of(link_in_region),
              "The run of its slots is a frame slot of DagArena, in the arena that holds the plan."},
    RosterRow{"crucible::TraceEntry", forms_of(link_in_region),
              "The runs of its arrays are frame slots of DagArena, in the arena that holds the entry."},
    RosterRow{"crucible::TraceNode", forms_of(link_in_region),
              "The link to the next node is a FrameLink of DagArena, so the link and its node live in one arena."},
    RosterRow{"crucible::RegionNode", forms_of(link_in_region, stage_handle),
              "The base TraceNode, the run of its ops and the link of its plan are links of DagArena.  The member "
              "compiled names a kernel of KernelArena across threads, and the arena of kernels owns the kernel."},
    RosterRow{"crucible::BranchNode", forms_of(link_in_region),
              "The base TraceNode and the run of its arms are links of DagArena."},
    RosterRow{"crucible::BranchNode::Arm", forms_of(link_in_region),
              "The target of an arm is a FrameLink of DagArena, in the arena of its branch."},
    RosterRow{"crucible::LoopNode", forms_of(link_in_region),
              "The base TraceNode, the link of its body and the run of its feedback edges are links of DagArena."},
    RosterRow{"crucible::TraceGraph", forms_of(link_in_region),
              "The four runs of its edges and offsets are ArenaRuns of the epoch of the scratch arena, which also "
              "holds the graph.  So the graph and its runs end with the epoch."},
    RosterRow{"crucible::PublishedRegion", forms_of(link_in_region),
              "The region store holds the record with its region, so the link of the region ends with the arena "
              "of the record."},
    RosterRow{"crucible::BuiltRegion", forms_of(link_in_region),
              "The parcel owns the arena of the region, and its DAG elements hold frame slots of that arena.  The "
              "predicate reads such an element as a borrow (foundation/core/ArenaFrame.h)."},
    RosterRow{"crucible::BuiltRegion::Parts", forms_of(link_in_region),
              "The parcel of a BuiltRegion owns its arena, and its DAG elements link inside it."},
    RosterRow{"crucible::QueuedRegion", forms_of(link_in_region),
              "The memory of a published region holds the push of the region beside its parts, so the link of the "
              "node ends with the arena of the parts."},
    RosterRow{"crucible::RegionMemory", forms_of(link_in_region),
              "One slot of the region store.  The parts own the arena, and the queued node and the published "
              "record name that arena, so each link ends with it."},
    RosterRow{"crucible::RecipePool::Slot", forms_of(link_in_region),
              "The recipe is a Ref of RecipeArena, in the arena of the pool."},
    RosterRow{"crucible::Vigil::LoadedRegion", forms_of(link_in_region),
              "The Box of the arena is its first member, and the region names that arena.  A move moves the Box, "
              "and the arena stays on the heap."},

    // A view of the first member.
    RosterRow{"crucible::PoolAllocator", forms_of(first_member_view, stage_handle),
              "The address and the bytes of a pooled slot name pool_, its first member.  A registered external slot "
              "names the bytes of an owner outside, and the scope of external slots of the context drops the slot "
              "before that owner ends."},

    // Static texts.
    RosterRow{"crucible::StaticCKernelTable", forms_of(static_texts),
              "The entries view a constexpr table of the vessel, and the publish door takes the table only under "
              "StaticStorageBrand."},
    RosterRow{"crucible::forge::ir001::Ir001OpInfo", forms_of(static_texts),
              "The name comes from the constexpr table of ir001_op_info."},
    RosterRow{"crucible::RecipeRegistry::Entry", forms_of(static_texts, link_in_region),
              "The name is a literal of recipe_names in read-only storage.  The recipe is a Ref of RecipeArena, and "
              "the pool of that arena outlives the registry."},
    RosterRow{"crucible::detail_recipe_registry::StarterSpec", forms_of(static_texts),
              "A row of the constexpr table kStarterRecipes, with a literal name."},
    RosterRow{"crucible::InternalSchemaName", forms_of(static_texts),
              "Its constructors are consteval, so its two parts are texts of the program image."},
    RosterRow{"crucible::perf::detail::ForeignName", forms_of(static_texts),
              "The macro CRUCIBLE_PERF_FOREIGN_NAME makes it from a string literal, so the pointer and the text "
              "name static storage."},
    RosterRow{"crucible::perf::detail::ForeignBytes", forms_of(static_texts),
              "The bytecode of a BPF object, which an embed unit of the build holds in static storage."},
    RosterRow{"crucible::perf::detail::LoadSpec", forms_of(static_texts),
              "Its names are ForeignName values, its bytecode is a ForeignBytes, and its two advice texts are "
              "literals."},
    RosterRow{"crucible::perf::detail::RingSpec", forms_of(static_texts),
              "Its load spec, its two map names and its fallback text name static storage."},

    // Keys of a store.
    RosterRow{"crucible::KernelCache::KernelCacheSlot::WriterHandle", forms_of(store_key),
              "The one linear writer of a claimed slot of the table of the cache.  The cache owns the slot, and "
              "publish ends the handle."},
    RosterRow{"crucible::KernelCache::KernelCacheSlot::ReaderHandle", forms_of(store_key),
              "A reader of one slot of the table of the cache, which owns the slot."},

    // Handles across stages, threads or objects.
    RosterRow{"crucible::BackgroundThread", forms_of(stage_handle, link_in_region, through_rows),
              "ring_ and meta_log_ name the rings of the Vigil, and region_ready_ and region_marks_ name the calls "
              "of its holder, which outlive the thread.  active_region_ and last_published_ name regions of its own "
              "region store, and owner_mailbox_ names a job in the frame of a caller that waits for it.  The region "
              "store and the uncompiled queue have rows of their own.  Open work: a generation for each long-lived "
              "non-owning handle, so a read after the end of its object fails."},
    RosterRow{"crucible::Vigil", forms_of(stage_handle, through_rows),
              "pending_region_, taken_region_ and pending_activation_ name regions of the region store of its "
              "background thread, which it holds as its last member.  Its replay state, region cache, held regions, "
              "transaction log, loads and background thread have rows of their own.  Open work: a generation for "
              "each long-lived non-owning handle, so a read after the end of its object fails."},
    RosterRow{"crucible::CrucibleContext", forms_of(stage_handle, through_rows),
              "active_region_ names a region that the Vigil holds while the context is in compiled mode.  Its "
              "engine and its pool have rows of their own.  Open work: a generation for each long-lived "
              "non-owning handle, so a read after the end of its object fails."},
    RosterRow{"crucible::ReplayEngine", forms_of(stage_handle),
              "cursor_ and current_ name entries of the active region of the context that owns the engine, and the "
              "context binds them again at each activation.  Open work: a generation for each long-lived "
              "non-owning handle, so a read after the end of its object fails."},
    RosterRow{"crucible::RegionCache", forms_of(stage_handle),
              "Each cell names a region of the region store across calls, with no expiry.  The Vigil owns the cache "
              "and the store.  Open work: a generation for each long-lived non-owning handle, so a read after the "
              "end of its object fails."},
    RosterRow{"crucible::KernelCache::KernelCacheSlot", forms_of(stage_handle),
              "kernel_ names a compiled kernel of KernelArena.  The arena of kernels owns the kernel and outlives "
              "the cache."},
    RosterRow{"crucible::RecipePool", forms_of(stage_handle, through_rows),
              "arena_ is a Ref of the RecipeArena of the owner of the pool, which outlives the pool.  Its slots have "
              "a row of their own."},
    RosterRow{"crucible::perf::WorkloadProfiler", forms_of(stage_handle),
              "senses_ borrows the Senses of the caller of mint_workload_profiler, which keeps the Senses past the "
              "profiler.  No product code calls the mint."},

    // Open rows.
    RosterRow{"crucible::cog::NicPortTargetCaps", forms_of(open),
              "gpu_direct_peers is a View into an arena that the class does not own.  Open work: make "
              "nic_caps.gpu_direct_peers of a discovery fact hold indexes of the peer identities in the snapshot, "
              "not a View."},
    RosterRow{"crucible::topology::DiscoveryNodeFact", forms_of(open, through_rows),
              "It holds a NicPortTargetCaps.  Open work: make nic_caps.gpu_direct_peers of a discovery fact hold "
              "indexes of the peer identities in the snapshot, not a View."},
    RosterRow{"crucible::cog::CogIdentity", forms_of(open),
              "vendor and model are vendor texts with no stated storage, and parent, children and the two neighbor "
              "lists are views into a snapshot that the class does not name.  Open work: product holders: state the "
              "storage of the texts and views of a cog identity and of a topology graph."},
    RosterRow{"crucible::topology::TopologyGraph", forms_of(open),
              "The views of its identities and edges borrow storage of an owner outside.  Open work: product "
              "holders: state the storage of the texts and views of a cog identity and of a topology graph."},
    RosterRow{"crucible::forge::ir001::PeerSetRef", forms_of(open),
              "A View of peer identities in an attribute of IR001.  Open work: the review of the IR design by the "
              "owner."},

    // Frame values.
    RosterRow{"crucible::TensorDimArray::ConstSlot", forms_of(frame_value),
              "The lane that the subscript of a block gives, for the expression that reads it."},
    RosterRow{"crucible::warden::CpuSetCursor", forms_of(frame_value),
              "The cursor of a loop over a CpuSet.  Only begin and end of the set make one, and the loop borrows "
              "the set."},
    RosterRow{"crucible::BackgroundThread::OwnerJob", forms_of(frame_value),
              "A job on the stack of a caller that waits until the publish stage runs the job."},
    RosterRow{"crucible::BackgroundThread::PublishStageView", forms_of(frame_value),
              "The doors of the publish stage for one job, on the thread of the stage, for the call of the job."},
    RosterRow{"crucible::BackgroundThread::OwnerMailboxScope", forms_of(frame_value),
              "The scope in which the publish stage holds the mailbox open."},
    RosterRow{"crucible::MatchedOp", forms_of(frame_value),
              "A token of one matched op of the active region.  It states a refers mark, and no result of a body of "
              "the compiled scope holds it."},
    RosterRow{"crucible::OpNest", forms_of(frame_value),
              "A nest of the record stack that a door makes as a local.  It cannot copy or move."},
    RosterRow{"crucible::VigilOpNest", forms_of(frame_value),
              "The nest of the Vigil that Vigil::with_op_nest makes as a local.  It cannot copy or move."},
    RosterRow{"crucible::CompiledScope", forms_of(frame_value),
              "The scope of the compiled mode of one context for one body.  It does not copy or move, and the "
              "result of the body holds no borrow."},

    // Call values.
    RosterRow{"crucible::TensorSizes", forms_of(call_value), "A view of the size lanes of a shape, for one read."},
    RosterRow{"crucible::TensorStrides", forms_of(call_value), "A view of the stride lanes of a shape, for one read."},
    RosterRow{"crucible::detail::TraceName", forms_of(call_value),
              "A name of the name table of a trace image, which borrows the bytes of the image for the load."},
    RosterRow{"crucible::MetaRun", forms_of(call_value),
              "The metadata records of one op, from a View of the caller, for one append to the log."},
    RosterRow{"crucible::DagDiff", forms_of(call_value),
              "The result of one diff of two DAGs: the two nodes where the walks part, in the arenas of the caller."},
    RosterRow{"crucible::BackgroundThread::RegionMarks", forms_of(call_value),
              "The result of one marks call: the regions that the holder names, for one sweep of the publish "
              "stage."},
    RosterRow{"crucible::BackgroundThread::Setup", forms_of(call_value),
              "The argument of the start of a BackgroundThread: the two calls of the holder, which outlive the "
              "thread."},
    RosterRow{"crucible::BuiltTrace", forms_of(call_value, through_rows),
              "The result of one build: the graph in the epoch of the scratch arena of the caller, and the parts of "
              "its region, which have a row of their own.  It carries the brand of the epoch."},
    RosterRow{"crucible::QueuePush", forms_of(call_value, through_rows),
              "The result of one push into the uncompiled queue.  Its QueuedRegion has a row of its own."},
    RosterRow{"crucible::KernelCache::KernelCacheSlotSnapshot", forms_of(call_value),
              "The copy of a slot that one read gives.  The kernel lives in KernelArena, which outlives the cache."},
    RosterRow{"crucible::ValidatedOp", forms_of(call_value),
              "One op of the record path: a Ref of its sealed ring entry and a View of its records, which live in "
              "the caller for the record of the op."},
    RosterRow{"crucible::ForeignView", forms_of(call_value),
              "The bytes of one external slot of an owner outside the program, for one call of with_foreign_views."},
    RosterRow{"crucible::cipher::federation::FederationEntryView", forms_of(call_value),
              "The payload borrows the input buffer of the parse of one entry."},
    RosterRow{"crucible::topology::TimestampedPacketView", forms_of(call_value),
              "The payload of one received packet, which borrows the receive buffer of the caller."},
    RosterRow{"crucible::topology::TimestampedPacket", forms_of(call_value),
              "The payload borrows the receive buffer of recv_with_hw_timestamp."},
    RosterRow{"crucible::topology::text::Field", forms_of(call_value),
              "A key and a value of one line of a parsed text, which borrow the text of the caller."},
    RosterRow{"crucible::SchemaNameParts", forms_of(call_value),
              "The two parts of a schema name borrow the characters of the name that the caller gives."},
    RosterRow{"crucible::SanitizedSchemaName", forms_of(call_value, through_rows),
              "A name from outside the process that passed sanitize_schema_name.  Its SchemaNameParts borrow the "
              "buffer of the caller of the door."},
    RosterRow{"crucible::SchemaNameReserve", forms_of(call_value),
              "It holds a CallRef, it has no copy and no move, and a door takes it by a const reference."},
    RosterRow{"crucible::detail_ser::Reader", forms_of(call_value),
              "The reader of one image, which borrows the bytes of the image for one parse."},
    RosterRow{"crucible::CheckedTraceImage", forms_of(call_value),
              "An image that check() accepted, which borrows the bytes of the image.  Only check() makes one."},

    // Borrows through rostered classes.
    RosterRow{"crucible::BgGraphPublish", forms_of(through_rows),
              "The message of one built region on a channel of the pipeline.  Its BuiltRegion has a row of its own."},
    RosterRow{"crucible::StartedBackgroundThread", forms_of(through_rows),
              "It holds the BackgroundThread, which has a row of its own, and its Running state, a class template "
              "of the comment rows."},
    RosterRow{"crucible::Vigil::ReplayState", forms_of(through_rows),
              "It holds the CrucibleContext of the Vigil, which has a row of its own."},
    RosterRow{"crucible::KernelCache", forms_of(through_rows),
              "Its table holds KernelCacheSlot, which has a row of its own."},
    RosterRow{"crucible::RecipeRegistry", forms_of(through_rows),
              "Its entries are RecipeRegistry::Entry, which has a row of its own."},
    RosterRow{"crucible::cntp::tcam::TcamTablePlan", forms_of(through_rows),
              "It holds a CogIdentity, which has an open row."},
    RosterRow{"crucible::cntp::_wip::gpu_direct::GpuDirectMrPlan", forms_of(through_rows),
              "It holds two CogIdentity values, which have an open row."},
    RosterRow{"crucible::cntp::_wip::gpu_direct::GpuDirectStoragePlan", forms_of(through_rows),
              "It holds two CogIdentity values, which have an open row."},
    RosterRow{"crucible::cntp::_wip::sharp::SharpFabricPlan", forms_of(through_rows),
              "It holds a CogIdentity, which has an open row."},
    RosterRow{"crucible::cog::sriov::SrIovPlan", forms_of(through_rows),
              "It holds a CogIdentity, which has an open row."},
    RosterRow{"crucible::cog::sriov::VfHandle", forms_of(through_rows),
              "It holds a CogIdentity, which has an open row."},
    RosterRow{"crucible::cog::nic::NicConfigPlan", forms_of(through_rows),
              "It holds a CogIdentity, which has an open row."},
    RosterRow{"crucible::topology::PtpHandle", forms_of(through_rows),
              "It holds a CogIdentity, which has an open row."},
    RosterRow{"crucible::forge::ir001::CollectiveAttrs", forms_of(through_rows),
              "It holds a PeerSetRef, which has an open row."},
    RosterRow{"crucible::forge::ir001::PointToPointAttrs", forms_of(through_rows),
              "It holds a CogIdentity, which has an open row."},
    RosterRow{"crucible::forge::ir001::BarrierAttrs", forms_of(through_rows),
              "It holds a PeerSetRef, which has an open row."},

    // Classes that the walk cannot read.
    RosterRow{"crucible::warden::CpuIdTag", forms_of(unreadable),
              "The tag of the Id alias CpuId.  The header declares it, and no unit defines it."},
    RosterRow{"crucible::cntp::Ipv4AddressBeTag", forms_of(unreadable),
              "The tag of the Id alias Ipv4AddressBe.  The header declares it, and no unit defines it."},
    RosterRow{"crucible::InputPositionTag", forms_of(unreadable),
              "The tag of the Id alias InputPosition.  The header declares it, and no unit defines it."},
    RosterRow{"crucible::OutputPositionTag", forms_of(unreadable),
              "The tag of the Id alias OutputPosition.  The header declares it, and no unit defines it."},
    RosterRow{"crucible::BlockPositionTag", forms_of(unreadable),
              "The tag of the Id alias BlockPosition.  The header declares it, and no unit defines it."},
    RosterRow{"crucible::observe::DefaultConcurrentHdrTag", forms_of(unreadable),
              "The default tag of a concurrent HdrHistogram.  The header declares it, and no unit defines it."},
    RosterRow{"crucible::perf::SchedSwitch::State", forms_of(unreadable),
              "src/perf/SchedSwitch.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::LockContention::State", forms_of(unreadable),
              "src/perf/LockContention.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::PmuSample::State", forms_of(unreadable),
              "src/perf/PmuSample.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::SchedTpBtf::State", forms_of(unreadable),
              "src/perf/SchedTpBtf.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::SenseHub::State", forms_of(unreadable),
              "src/perf/SenseHub.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::SenseHubV2::State", forms_of(unreadable),
              "src/perf/SenseHubV2.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::SyscallLatency::State", forms_of(unreadable),
              "src/perf/SyscallLatency.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::SyscallTpBtf::State", forms_of(unreadable),
              "src/perf/SyscallTpBtf.cpp defines it, and no header shows it."},
    RosterRow{"crucible::BackgroundThread::Pipeline", forms_of(unreadable),
              "src/BackgroundThread.cpp defines it, and no header shows it."},
    RosterRow{"crucible::cipher::CompiledBody", forms_of(unreadable),
              "A consumer defines it in its own unit, and the header never reads it."},
    RosterRow{"crucible::testing::UncheckedSchemaNameDoor", forms_of(unreadable),
              "A test door that test/test_vessel_c_entries.cpp defines."},
};

// The capacity of a qualified name of a class, and of the text of the faults.
constexpr std::size_t kNameCapacity = 256;
constexpr std::size_t kFaultCapacity = 4096;

// The most faults that the text of the faults spells.  The text counts the
// faults past it.
constexpr std::size_t kFaultsSpelled = 4;

using ClassName = ::fixy::FixedText<kNameCapacity>;
using FaultText = ::foundation::diag::row_mismatch_text<kFaultCapacity>;

// The verdict of the walk: the text of the faults, empty when the roster and
// the walk agree, and the counts of the walk.
struct RosterVerdict {
    FaultText faults{};
    std::size_t classes = 0;
    std::size_t holding = 0;
    std::size_t unreadable = 0;
};

[[nodiscard]] consteval std::meta::access_context everywhere() { return std::meta::access_context::unchecked(); }

// The characters of a text that a query of reflection gives, in static
// storage.
template <class Text>
[[nodiscard]] consteval ::fixy::TextView static_text_of(Text const& text) {
    return ::fixy::mint_static_text(std::define_static_string(text));
}

// True for the inline namespace of the SIMD level, whose name differs from one
// configuration to the next.
[[nodiscard]] consteval bool is_level_namespace(std::meta::info scope) {
    return std::meta::is_namespace(scope) && std::meta::has_identifier(scope)
        && static_text_of(std::meta::identifier_of(scope))
               == ::fixy::TextView{CRUCIBLE_ROSTER_TEXT_OF(CRUCIBLE_SIMD_TARGET)};
}

// True when a value of the type holds a borrow: HoldsNoBorrow is false.
[[nodiscard]] consteval bool holds_borrow(std::meta::info type) {
    return !std::meta::extract<bool>(std::meta::substitute(^^::foundation::core::HoldsNoBorrow, {type}));
}

consteval void append_text(ClassName& name, ::fixy::TextView text) {
    name.append(text).expect("the qualified name of a product class fits in kNameCapacity characters");
}

// Puts the name of the scope and of each scope around it, with no inline
// namespace of the SIMD level.  Complexity: linear in the depth of the scope.
consteval void append_scope(ClassName& name, std::meta::info scope) {
    if (scope == ^^::) return;
    append_scope(name, std::meta::parent_of(scope));
    if (is_level_namespace(scope)) return;
    if (name.size() != 0) append_text(name, "::");
    if (std::meta::has_identifier(scope)) {
        append_text(name, static_text_of(std::meta::identifier_of(scope)));
    } else {
        append_text(name, "(anonymous)");
    }
}

[[nodiscard]] consteval ClassName name_of(std::meta::info type) {
    ClassName name{};
    append_scope(name, type);
    return name;
}

// The text of the first base or member of the class that holds a borrow, for
// the fault of a class with no row.  A reference member is a borrow.  A class
// with no such part states a borrow mark of its own.  The read of the parts is
// the one read of foundation/reflect/TypeComponents.h: each base, and then
// each data member in its order.
[[nodiscard]] consteval ::fixy::TextView first_part_with_borrow(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{type, true})) {
        if (!part.was_reference && !holds_borrow(part.type)) continue;
        if (part.member == std::meta::info{}) return static_text_of(std::meta::display_string_of(part.type));
        return static_text_of(std::meta::display_string_of(part.member));
    }
    return "the class itself, which states a borrow mark";
}

// What the walk finds for one row.
enum class RowState : std::uint8_t {
    not_found,
    found,
};

// Whether this unit shows the definition of a class.
enum class ClassReach : std::uint8_t {
    complete,
    incomplete,
};

// The judge of one walk: it reads each class one time, and it keeps the state
// of each row and the faults.
class RosterJudge {
public:
    // Reads each class of the scope, and of each namespace and class in it.
    // The visitor gives false for each member, so find_member of
    // foundation/reflect/Members.h visits each member.  Complexity: linear in
    // the members of the scope, and one walk of the predicate for each
    // complete class.
    consteval void judge_scope(std::meta::info scope) {
        static_cast<void>(
            ::foundation::reflect::find_member(scope, everywhere(), [this](std::meta::info member) consteval {
                judge_member(member);
                return false;
            }));
    }

    // Adds a fault for each row that the walk did not find, and gives the
    // verdict.
    [[nodiscard]] consteval RosterVerdict finish() {
        for (::fixy::Index<kRosterRows> const index : kBorrowRoster.indices()) {
            RosterRow const& row = kBorrowRoster.at(index);
            if (row_states_.at(index) == RowState::found) continue;
            add_fault("the row of ", row.name,
                      " in kBorrowRoster names no class of the namespace crucible that holds a borrow or that the "
                      "walk cannot read, or an earlier row names the same class.  Remove the row, or write the name "
                      "of the class again");
        }
        if (faults_past_spelled_ != 0) {
            verdict_.faults.append("And more faults past the faults above.");
        }
        return verdict_;
    }

private:
    // Judges one member of a scope: a namespace, a class, or a member that is
    // neither.
    consteval void judge_member(std::meta::info member) {
        if (std::meta::is_namespace(member)) {
            if (!std::meta::is_namespace_alias(member)) judge_scope(member);
        } else if (std::meta::is_type(member) && !std::meta::is_type_alias(member)
                   && (std::meta::is_class_type(member) || std::meta::is_union_type(member))) {
            judge_class(member);
            if (std::meta::is_complete_type(member)) judge_scope(member);
        }
    }

    // Judges one class.  A complete class with no borrow needs no row.
    consteval void judge_class(std::meta::info type) {
        ++verdict_.classes;
        ClassReach const reach = std::meta::is_complete_type(type) ? ClassReach::complete : ClassReach::incomplete;
        if (reach == ClassReach::complete && !holds_borrow(type)) return;
        if (reach == ClassReach::complete) {
            ++verdict_.holding;
        } else {
            ++verdict_.unreadable;
        }
        ClassName const name = name_of(type);
        for (::fixy::Index<kRosterRows> const index : kBorrowRoster.indices()) {
            RosterRow const& row = kBorrowRoster.at(index);
            if (row.name != name.view()) continue;
            row_states_.set(index, RowState::found);
            judge_row(row, reach);
            return;
        }
        if (reach == ClassReach::complete) {
            ::fixy::TextView const part = first_part_with_borrow(type);
            add_fault("the product class ", name.view(), " holds a borrow in its part ", part,
                      " and has no row in kBorrowRoster.  Give the class a row with the form of each part that "
                      "holds a borrow, or give the part a type that holds no borrow");
        } else {
            add_fault("the product class ", name.view(),
                      " is not complete in this unit, so the walk cannot read it.  Give it a row of the form "
                      "unreadable that states where its definition is, or include the header that defines it");
        }
    }

    // Judges the row of one class that the walk found.
    consteval void judge_row(RosterRow const& row, ClassReach reach) {
        bool const states_unreadable = row.forms.test(BorrowForm::unreadable);
        if (row.forms.is_empty() || row.reason.size() == 0) {
            add_fault("the row of ", row.name, " in kBorrowRoster states no form or no reason");
        } else if (states_unreadable && row.forms.size() != 1) {
            add_fault("the row of ", row.name, " in kBorrowRoster states the form unreadable beside another form");
        } else if (reach == ClassReach::complete && states_unreadable) {
            add_fault("the row of ", row.name,
                      " in kBorrowRoster states the form unreadable, but the class is complete in this unit.  Give "
                      "the row the form of each part that holds a borrow");
        } else if (reach == ClassReach::incomplete && !states_unreadable) {
            add_fault("the product class ", row.name,
                      " is not complete in this unit, so the walk cannot read it.  Give its row the form "
                      "unreadable and the cause");
        }
    }

    // Puts one fault into the text of the faults.  Each part is a TextView or a
    // string literal.  The text spells at most kFaultsSpelled faults.
    template <class... Parts>
    consteval void add_fault(Parts const&... parts) {
        if (faults_spelled_ == kFaultsSpelled) {
            ++faults_past_spelled_;
            return;
        }
        ++faults_spelled_;
        (verdict_.faults.append(parts), ...);
        verdict_.faults.append(".  ");
    }

    ::fixy::FixedArray<RowState, kRosterRows> row_states_{};
    RosterVerdict verdict_{};
    std::size_t faults_spelled_ = 0;
    std::size_t faults_past_spelled_ = 0;
};

[[nodiscard]] consteval RosterVerdict judge_roster() {
    RosterJudge judge{};
    judge.judge_scope(^^::crucible);
    return judge.finish();
}

constexpr RosterVerdict kVerdict = judge_roster();

static_assert(kVerdict.faults.size() == 0, kVerdict.faults);
static_assert(kVerdict.classes > kRosterRows,
              "the walk read fewer classes than the roster has rows, so it read almost no product header");

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out,
                   "test_product_borrow_roster: {} classes of the namespace crucible, {} hold a borrow, {} that the "
                   "walk cannot read\n",
                   kVerdict.classes, kVerdict.holding, kVerdict.unreadable);
    for (BorrowForm const form : kForms) {
        std::size_t rows = 0;
        for (RosterRow const& row : kBorrowRoster) {
            if (row.forms.test(form)) ++rows;
        }
        ::fixy::report(::fixy::Sink::Out, "  {}: {} rows\n", ::fixy::enum_name_text(form), rows);
    }
    ::fixy::report(::fixy::Sink::Out, "test_product_borrow_roster: {} rows: PASSED\n", kRosterRows);
    return 0;
}
