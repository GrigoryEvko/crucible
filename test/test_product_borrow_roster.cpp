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
// borrow_roster.h holds the walk and the forms of a row.  product_headers.h, which
// test/layer/CMakeLists.txt writes, includes each product header that compiles
// alone.  So a new header joins the walk with no edit here.  The walk fails
// closed: a class whose definition this unit cannot see stops the build,
// unless its row states the form unreadable and the cause.
//
// The walk reads no class template, because a member of a template is known
// only for an instance.  These class templates hold a borrow.  The census of
// the containers of the base and this walk found them:
//   RegionMemoryOf<Record>                     the parts own the arena, and the
//                                              queued node and the record name it
//   QueuePush<Key>                             the QueuedRegion of one push
//   BackgroundThread::Running<Scope>          the handle of a running pipeline
//
// The walk does not reach a class of vessel/, because its headers need
// PyTorch, or a class that only a source file defines.

#include "borrow_roster.h"
#include "product_headers.h"

#include <fixy/Core.h>

#include <cstddef>

namespace {

constexpr std::size_t kRosterRows = 108;

using ::borrow_roster::BorrowForm;
using ::borrow_roster::forms_of;
using ::borrow_roster::RosterRow;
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
    RosterRow{"crucible::RegionNode", forms_of(link_in_region),
              "The base TraceNode, the run of its ops and the link of its plan are links of DagArena.  The member "
              "compiled owns a share of the arena of its kernel."},
    RosterRow{"crucible::BranchNode", forms_of(link_in_region),
              "The base TraceNode and the run of its arms are links of DagArena."},
    RosterRow{"crucible::BranchNode::Arm", forms_of(link_in_region),
              "The target of an arm is a FrameLink of DagArena, in the arena of its branch."},
    RosterRow{"crucible::LoopNode", forms_of(link_in_region),
              "The base TraceNode, the link of its body and the run of its feedback edges are links of DagArena."},
    RosterRow{"crucible::TraceGraph", forms_of(link_in_region),
              "The four runs of its edges and offsets are ArenaRuns of the epoch of the scratch arena, which also "
              "holds the graph.  So the graph and its runs end with the epoch."},
    RosterRow{"crucible::BackgroundThread::StoredRegion", forms_of(link_in_region),
              "The region store holds the record with its region, so the link of the region ends with the arena "
              "of the record.  The key of the record gives no value after the store releases the region."},
    RosterRow{"crucible::BackgroundThread::PublishedRegion", forms_of(call_value),
              "One publication, which lives for the call of the region callback.  The store holds the region and its "
              "record for that time."},
    RosterRow{"crucible::BuiltRegion", forms_of(link_in_region),
              "The parcel owns the arena of the region, and its DAG elements hold frame slots of that arena.  The "
              "predicate reads such an element as a borrow (foundation/core/ArenaFrame.h)."},
    RosterRow{"crucible::BuiltRegion::Parts", forms_of(link_in_region),
              "The parcel of a BuiltRegion owns its arena, and its DAG elements link inside it."},
    RosterRow{"crucible::PlannedRegion", forms_of(link_in_region),
              "The parts of a BuiltRegion own the arena of its parcel, and the DAG elements link inside it."},
    RosterRow{"crucible::QueuedRegion", forms_of(link_in_region),
              "The memory of a published region holds the push of the region beside its parts, so the link of the "
              "node ends with the arena of the parts."},
    RosterRow{"crucible::RecipePool::Slot", forms_of(link_in_region),
              "The recipe is a Ref of RecipeArena, in the arena of the pool."},

    // The dependent of a pair, and its holder.
    RosterRow{"crucible::PoolSlots", forms_of(paired_dependent, stage_handle),
              "The address and the bytes of a pooled slot name the block of the pair that holds the columns, and so "
              "does base.  The pair ends the columns before the block.  A registered external slot names the bytes of "
              "an owner outside, and the scope of external slots of the context drops the slot before that owner "
              "ends."},
    RosterRow{"crucible::PoolAllocator", forms_of(through_rows),
              "slots_ is the pair of its block and of its PoolSlots, which has a row of its own."},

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
    RosterRow{"crucible::perf::detail::LoadSpec", forms_of(static_texts),
              "Its name and its two advice texts are literals, and its bytecode is the bytes of a BPF object, which "
              "an embed unit of the build holds in static storage."},
    RosterRow{"crucible::perf::detail::RingSpec", forms_of(static_texts),
              "Its load spec and its two map names name static storage."},
    RosterRow{"crucible::perf::detail::HubProgram", forms_of(static_texts),
              "A row of the constexpr table kHubPrograms, with a literal name."},
    RosterRow{"crucible::perf::detail::HubCall", forms_of(static_texts),
              "A row of the constexpr table kHubCalls, with a literal name."},

    // Keys of a store.
    RosterRow{"crucible::KernelCache::KernelCacheSlot::WriterHandle", forms_of(store_key),
              "The one linear writer of a claimed slot of the table of the cache.  The cache owns the slot, and "
              "publish ends the handle."},
    RosterRow{"crucible::KernelCache::KernelCacheSlot::ReaderHandle", forms_of(store_key),
              "A reader of one slot of the table of the cache, which owns the slot."},

    // Handles across stages, threads or objects.
    RosterRow{"crucible::BackgroundThread", forms_of(stage_handle, link_in_region, through_rows),
              "ring_ and meta_log_ name the rings of the Vigil, and region_ready_ and region_marks_ name the calls "
              "of its holder, which outlive the thread.  owner_mailbox_ names a job in the frame of a caller that "
              "waits for it.  last_published_ and base_region_ are keys of its own region store.  The region store, "
              "the uncompiled queue and the state of the build stage have rows of their own."},
    RosterRow{"crucible::BackgroundThread::BuildState", forms_of(through_rows),
              "base is the RegionBase of the build stage, which has a row of its own."},
    RosterRow{"crucible::RegionBase", forms_of(stage_handle),
              "Its three Views name runs of the last region that the build stage sent.  The publish stage keeps the "
              "memory of that region until it receives a later one, and the build stage takes its new base before "
              "it sends that one.  So the channel orders the end of the Views and the end of the memory."},
    RosterRow{"crucible::Vigil", forms_of(stage_handle, through_rows),
              "pending_region_ names the record of a region of the region store of its background thread, which it "
              "holds as its last member.  The store keeps the record of the slot as the handed region, and the take "
              "copies the record out.  Its holders hold keys of its table of leases.  Its replay state, region "
              "cache, table of leases, transaction log, loads, background thread and config have rows of their "
              "own."},
    RosterRow{"crucible::VigilRecorder", forms_of(stage_handle),
              "vigil_ names the Vigil whose base the recorder is.  A Vigil has no copy and no move, so the recorder "
              "ends with its target."},
    RosterRow{"crucible::Vigil::CipherRoot", forms_of(stage_handle),
              "roots borrows the root set of the owner of the Vigil, which outlives the Vigil: the end of a set "
              "while a borrow of it lives ends the process."},
    RosterRow{"crucible::Vigil::Config", forms_of(through_rows),
              "cipher_root holds the CipherRoot of the store of the Vigil, which has a row of its own."},
    RosterRow{"crucible::Vigil::TakenRecord", forms_of(stage_handle),
              "A copy of the record of the publication slot for the call of a take.  The region takes its lease in "
              "the first write of the leases after the take, before any other lease changes."},
    RosterRow{"crucible::Vigil::WatchdogStart", forms_of(stage_handle),
              "roots borrows the root set of the caller of the mint of a Vigil with a watchdog.  The construction "
              "of the Vigil consumes the start, so the borrow ends before the mint returns."},
    RosterRow{"crucible::HeldRegions", forms_of(stage_handle, through_rows),
              "Its table of leases holds the region of each lease.  Its cells hold store words, which name no "
              "memory.  The lease has a row of its own."},
    RosterRow{"crucible::HeldRegions::Lease", forms_of(stage_handle),
              "The region of a lease lives in the region store of the pipeline or in the arena of a load of the "
              "Vigil.  The sweep frees no region whose store word a cell holds, and a load ends only when no lease "
              "names its slot."},
    RosterRow{"crucible::CrucibleContext", forms_of(stage_handle, through_rows),
              "table_ names the table of leases of its foreground, which the holder of the context declares first, "
              "and the marked constructor gives the context the loan of the table.  region_ names the region of "
              "the lease that its private holder guard_ holds in that table, and only its doors activate, "
              "switch_region and deactivate change the two together.  Its engine and its pool have rows of their "
              "own."},
    RosterRow{"crucible::ReplayEngine", forms_of(stage_handle),
              "cursor_ and current_ name entries of the region of the lease of the guard of the context that owns "
              "the engine.  The context binds them only from that lease, after its guard took it, so the lease "
              "holds each entry that they name."},
    RosterRow{"crucible::RecipePool", forms_of(stage_handle, through_rows),
              "arena_ is a Ref of the RecipeArena of the owner of the pool, which outlives the pool.  Its slots have "
              "a row of their own."},
    RosterRow{"crucible::cipher::GaplessSession", forms_of(stage_handle),
              "log_ owns the restored log in a Box.  The log holds its writer beside its events, and the writer names "
              "them.  The log does not move, and it ends the writer before the events."},
    RosterRow{"crucible::cipher::PartialSession", forms_of(stage_handle),
              "log_ owns the restored log in a Box, as the log_ of a GaplessSession does."},

    // Open rows.
    RosterRow{"crucible::forge::ir001::PeerSetRef", forms_of(open),
              "A View of peer identities in an attribute of IR001.  Open work: the review of the IR design by the "
              "owner."},

    // Frame values.
    RosterRow{"crucible::TensorDimArray::ConstSlot", forms_of(frame_value),
              "The lane that the subscript of a block gives, for the expression that reads it."},
    RosterRow{"crucible::BackgroundThread::OwnerJob", forms_of(frame_value),
              "A job on the stack of a caller that waits until the publish stage runs the job."},
    RosterRow{"crucible::BackgroundThread::PublishStageView", forms_of(frame_value),
              "The doors of the publish stage for one job, on the thread of the stage, for the call of the job."},
    RosterRow{"crucible::BackgroundThread::OwnerMailboxScope", forms_of(frame_value),
              "The scope in which the publish stage holds the mailbox open."},
    RosterRow{"crucible::PendingOps::FrontBlocks", forms_of(frame_value),
              "The blocks of one cut, each part with a borrow of its queue of the held ops.  The detect stage takes "
              "them and consumes them in the one call that cuts an iteration."},
    RosterRow{"crucible::BackedPoolView", forms_of(frame_value),
              "The proof names its pool and the block of the pool, and the field audit of a ScopedView keeps it out of "
              "each class.  A change that ends the block ends the proof, which the kind stale-borrow holds."},
    RosterRow{"crucible::MatchedOp", forms_of(frame_value),
              "A token of one matched op of the active region.  It states a refers mark, and no result of a body of "
              "the compiled scope holds it."},
    RosterRow{"crucible::OpNest", forms_of(frame_value),
              "A nest of the record stack that a door makes as a local.  It cannot copy or move."},
    RosterRow{"crucible::VigilOpNest", forms_of(frame_value),
              "The nest of the Vigil that VigilRecorder::with_op_nest makes as a local.  It cannot copy or move."},
    RosterRow{"crucible::CompiledScope", forms_of(frame_value),
              "The scope of the compiled mode of one context for one body.  It does not copy or move, and the "
              "result of the body holds no borrow."},
    RosterRow{"crucible::KernelScope", forms_of(frame_value),
              "The scope of the kernels names the compiled scope of the same call of with_kernels.  It does not copy "
              "or move, and the result of the body holds no borrow."},
    RosterRow{"crucible::topology::TopologyGraph", forms_of(frame_value),
              "with_graph of a discovery snapshot makes the graph as a local for one body, over the tables of the "
              "snapshot.  The graph does not copy or move, and the result of the body holds no borrow."},

    // Call values.
    RosterRow{"crucible::TensorSizes", forms_of(call_value), "A view of the size lanes of a shape, for one read."},
    RosterRow{"crucible::TensorStrides", forms_of(call_value), "A view of the stride lanes of a shape, for one read."},
    RosterRow{"crucible::UncheckedSizes", forms_of(call_value),
              "The argument of one fill of a descriptor: a view of the sizes of a tensor of the front end."},
    RosterRow{"crucible::UncheckedStrides", forms_of(call_value),
              "The argument of one fill of a descriptor: a view of the strides of a tensor of the front end."},
    RosterRow{"crucible::detail::TraceName", forms_of(call_value),
              "A name of the name table of a trace image, which borrows the bytes of the image for the load."},
    RosterRow{"crucible::DagDiff", forms_of(call_value),
              "The result of one diff of two DAGs: the two nodes where the walks part, in the arenas of the caller."},
    RosterRow{"crucible::BackgroundThread::Setup", forms_of(call_value),
              "The argument of the start of a BackgroundThread: the two calls of the holder, which outlive the "
              "thread."},
    RosterRow{"crucible::BuiltTrace", forms_of(call_value, through_rows),
              "The result of one build: the graph in the epoch of the scratch arena of the caller, and the parts of "
              "its region, which have a row of their own.  It carries the brand of the epoch."},
    RosterRow{"crucible::KernelCache::KernelCacheSlotSnapshot", forms_of(call_value),
              "The copy of a slot that one read gives.  The cache keeps the kernel until its own end."},
    RosterRow{"crucible::ValidatedOp", forms_of(call_value),
              "One op of the record path: a Ref of its sealed ring entry and a View of its records, which live in "
              "the caller for the record of the op."},
    RosterRow{"crucible::MetaLog::ReservedRecords", forms_of(call_value),
              "The free places of the records of one op: a View of these records, which live in the caller for the "
              "record of the op.  The reservation and the put stand in one record function."},
    RosterRow{"crucible::ForeignView", forms_of(call_value),
              "The bytes of one external slot of an owner outside the program, for one call of with_foreign_views."},
    RosterRow{"crucible::Cipher::RegionCommit", forms_of(call_value),
              "The argument of one commit of many regions: a Ref of a region in the arena of the caller, for the "
              "call.  The store copies the image of the region."},
    RosterRow{"crucible::cipher::federation::FederationEntryView", forms_of(call_value),
              "The payload borrows the input buffer of the parse of one entry."},
    RosterRow{"crucible::topology::TimestampedPacketView", forms_of(call_value),
              "The payload of one received packet, which borrows the receive buffer of the caller."},
    RosterRow{"crucible::topology::TimestampedPacket", forms_of(call_value),
              "The payload borrows the receive buffer of recv_with_hw_timestamp."},
    RosterRow{"crucible::topology::text::Field", forms_of(call_value),
              "A key and a value of one line of a parsed text, which borrow the text of the caller."},
    RosterRow{"crucible::perf::proc_text::SnmpColumn", forms_of(call_value),
              "The names of a protocol and of its column, which borrow the texts that the caller gives."},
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
    RosterRow{"crucible::perf::detail::ObjectMap", forms_of(call_value),
              "The first value of the constants is a View of the bytes of the BPF object that the caller of "
              "read_object_model gives."},
    RosterRow{"crucible::perf::detail::ObjectProgram", forms_of(call_value),
              "The section and the instructions are Views of the bytes of the BPF object that the caller of "
              "read_object_model gives."},
    RosterRow{"crucible::perf::detail::ObjectModel", forms_of(call_value, through_rows),
              "The records of the programs borrow the bytes of the BPF object that the caller of read_object_model "
              "gives.  Its maps and its programs have rows of their own."},
    RosterRow{"crucible::perf::detail::ObjectLoadOptions", forms_of(call_value),
              "The name is a text of the caller of one load, and the watched task lives in the frame of the door that "
              "read its ids."},
    RosterRow{"crucible::perf::detail::LoadFacts", forms_of(call_value),
              "The type records of the kernel and the ids of the calling thread, which live in the frame of "
              "with_load_facts."},
    RosterRow{"crucible::perf::detail::SharedParts", forms_of(call_value),
              "The type records, the maps and the license of one load, which are locals of load_parts."},

    // Borrows through rostered classes.
    RosterRow{"crucible::BgGraphPublish", forms_of(through_rows),
              "The message of one built region on a channel of the pipeline.  Its BuiltRegion has a row of its own."},
    RosterRow{"crucible::StartedBackgroundThread", forms_of(through_rows),
              "It holds the BackgroundThread, which has a row of its own, and no handle of it."},
    RosterRow{"crucible::Vigil::ReplayState", forms_of(through_rows),
              "It holds the CrucibleContext of the Vigil, which has a row of its own."},
    RosterRow{"crucible::RecipeRegistry", forms_of(through_rows),
              "Its entries are RecipeRegistry::Entry, which has a row of its own."},
    RosterRow{"crucible::forge::ir001::CollectiveAttrs", forms_of(through_rows),
              "It holds a PeerSetRef, which has an open row."},
    RosterRow{"crucible::forge::ir001::BarrierAttrs", forms_of(through_rows),
              "It holds a PeerSetRef, which has an open row."},

    // Classes that the walk cannot read.
    RosterRow{"crucible::cntp::Ipv4AddressBeTag", forms_of(unreadable),
              "The tag of the Id alias Ipv4AddressBe.  The header declares it, and no unit defines it."},
    RosterRow{"crucible::BlockPositionTag", forms_of(unreadable),
              "The tag of the Id alias BlockPosition.  The header declares it, and no unit defines it."},
    RosterRow{"crucible::observe::DefaultConcurrentHdrTag", forms_of(unreadable),
              "The default tag of a concurrent HdrHistogram.  The header declares it, and no unit defines it."},
    RosterRow{"crucible::perf::detail::HubJob", forms_of(unreadable),
              "src/perf/SenseHubStart.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::detail::HubThreadDoor", forms_of(unreadable),
              "The door to the constructors of the two handles.  src/perf/SenseHubStart.cpp defines it."},
    RosterRow{"crucible::perf::SchedSwitch::State", forms_of(unreadable),
              "src/perf/SchedSwitch.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::LockContention::State", forms_of(unreadable),
              "src/perf/LockContention.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::PmuSample::State", forms_of(unreadable),
              "src/perf/PmuSample.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::SchedTpBtf::State", forms_of(unreadable),
              "src/perf/SchedTpBtf.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::SenseHub::State", forms_of(unreadable),
              "src/perf/SenseHubState.h defines it for the two source files of the hub, and no other header shows it."},
    RosterRow{"crucible::perf::SenseHubV2::State", forms_of(unreadable),
              "src/perf/SenseHubV2.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::StealClock::State", forms_of(unreadable),
              "src/perf/StealClock.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::SyscallLatency::State", forms_of(unreadable),
              "src/perf/SyscallLatency.cpp defines it, and no header shows it."},
    RosterRow{"crucible::perf::SyscallTpBtf::State", forms_of(unreadable),
              "src/perf/SyscallTpBtf.cpp defines it, and no header shows it."},
    RosterRow{"crucible::BackgroundThread::Pipeline", forms_of(unreadable),
              "src/BackgroundThread.cpp defines it, and no header shows it."},
    RosterRow{"crucible::cipher::CompiledBody", forms_of(unreadable),
              "A consumer defines it in its own unit, and the header never reads it."},
};

constexpr ::borrow_roster::RosterVerdict kVerdict = ::borrow_roster::judge_roster<kBorrowRoster>(^^::crucible);

static_assert(kVerdict.faults.size() == 0, kVerdict.faults);
static_assert(kVerdict.classes > kRosterRows,
              "the walk read fewer classes than the roster has rows, so it read almost no product header");

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out,
                   "test_product_borrow_roster: {} classes of the namespace crucible, {} hold a borrow, {} that the "
                   "walk cannot read\n",
                   kVerdict.classes, kVerdict.holding, kVerdict.unreadable);
    for (BorrowForm const form : ::borrow_roster::kForms) {
        std::size_t rows = 0;
        for (RosterRow const& row : kBorrowRoster) {
            if (row.forms.test(form)) ++rows;
        }
        ::fixy::report(::fixy::Sink::Out, "  {}: {} rows\n", ::fixy::enum_name_text(form), rows);
    }
    ::fixy::report(::fixy::Sink::Out, "test_product_borrow_roster: {} rows: PASSED\n", kRosterRows);
    return 0;
}
