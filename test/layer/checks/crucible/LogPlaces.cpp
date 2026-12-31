// The compile-time checks of crucible/LogPlaces.h.

#include <crucible/LogPlaces.h>

#include <crucible/BackgroundThread.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/TensorMeta.h>
#include <fixy/Core.h>

namespace crucible::detail::log_places_checks {

// What the build stage sends on, and what a region holds, name no record of the log.
static_assert(NamesNoLogPlace<BgGraphPublish> && NamesNoLogPlace<BuiltRegion::Parts>);
static_assert(NamesNoLogPlace<TraceEntry> && NamesNoLogPlace<TensorMeta> && NamesNoLogPlace<TensorSlot>
              && NamesNoLogPlace<StorageSource> && NamesNoLogPlace<ScalarTailSlot>);

// The message to the build stage does: its floors and its held ops.
static_assert(!NamesNoLogPlace<BgBuildWork> && !NamesNoLogPlace<HeldRecords>);

// The walk finds a name in a member, in a sum, in an array, in a run of the heap and in the object of
// a Box.
struct WithIndex final {
    MetaIndex start{};
};
struct InASum final {
    ::fixy::Option<WithIndex> held{};
};
struct InAnArray final {
    ::fixy::FixedArray<MetaIndex, 2> held{};
};
struct InARun final {
    ::fixy::HeapArray<HeldRecords> held{};
};
struct InABox final {
    ::fixy::Option<::fixy::Box<WithIndex>> held{};
};
struct WithView final {
    MetaLogConsumerView log;
};
static_assert(!NamesNoLogPlace<WithIndex> && !NamesNoLogPlace<InASum> && !NamesNoLogPlace<InAnArray>
              && !NamesNoLogPlace<InARun> && !NamesNoLogPlace<InABox> && !NamesNoLogPlace<WithView>);

}  // namespace crucible::detail::log_places_checks
