#pragma once

// The dispatch of a recorded operation to its Vigil: the body of
// append_trace_entry, which record_kernel.h declares for each kernel.
//
// One function serves each operator of the same capacity, mutability and kernel
// family.  record_families.cpp compiles the function for each family of the table
// of the operators, and no other unit does.

#include "eager_numerics.h"
#include "entry_slots.h"
#include "record_kernel.h"

#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>
#include <crucible/Vigil.h>
#include <crucible/VigilRecorder.h>
#include <fixy/Core.h>
#include <foundation/Platform.h>

#include <cstdint>

namespace crucible::vessel {

// The functions of this file take the parts of a Recording (RecordedParts of
// record_kernel.h), which hold everything but the nest.

// The scalar slots of an entry, from the Recording of its operation.
template <uint32_t Capacity, class Home>
void write_recorded_scalars(crucible::TraceRing::Entry& entry,
                            const RecordedParts<Capacity, false, Home>& recording) noexcept {
    write_scalar_slots(entry, recording.scalars);
}

template <uint32_t Capacity, class Home>
void write_recorded_scalars(crucible::TraceRing::Entry& entry,
                            const RecordedParts<Capacity, true, Home>& recording) noexcept {
    write_scalar_slots(entry, recording.scalars, recording.seats.overflow());
}

// The tail of a Recording goes to the Vigil just before the dispatch of its
// operation (give_scalar_tail of entry_slots.h).  Each operation of the
// redispatch reached the Vigil before this call, so the tail belongs to this
// operation.
template <uint32_t Capacity, class Home>
CRUCIBLE_INLINE void give_recorded_tail(crucible::OpRecordStack& /*stack*/,
                                        const RecordedParts<Capacity, false, Home>& /*recording*/) noexcept {}

template <uint32_t Capacity, class Home>
CRUCIBLE_INLINE void give_recorded_tail(crucible::OpRecordStack& stack,
                                        const RecordedParts<Capacity, true, Home>& recording) noexcept {
    if (gives_tail(recording.scalars, recording.seats.overflow())) [[unlikely]]
        give_scalar_tail(stack, recording.scalars, recording.seats.overflow());
}

// Builds the entry of a Recording that fill_meta described in full, and hands
// it to the Vigil (append_trace_entry).  The Vigil builds the entry in the
// slot of the ring or of the replay, so this frame holds no entry and does
// not realign the stack.  The test of the refused description stays out of
// this frame.  Never inlined, for the reason of append_trace_entry.
template <bool IsMutable, bool IsForeach, uint32_t Capacity, bool MayOverflow, class Home>
[[gnu::noinline]] void append_built_entry_(RecordedParts<Capacity, MayOverflow, Home>& recording,
                                           crucible::SchemaHash schema_hash, EntryDispatchKeys dispatch_keys,
                                           crucible::VigilOpNest const& nest, crucible::ScopeHash scope_hash) {
    crucible::Vigil& vigil = *nest.vigil();
    const crucible::OpFlags op_flags = entry_op_flags<IsMutable, IsForeach>(dispatch_keys);

    // The door of the source of one op (with_recorded_source of
    // crucible/ValidatedOp.h) takes the one writer of the records from the
    // Recording, so no code writes them after the door.  The build of the
    // source writes the two counts of the entry, and the door cuts the run of
    // the records from the same counts.
    //
    // The trust ladder is discharged at compile time by the ceiling door of
    // the ladder. Each count of records of the Recording is at most Capacity,
    // and the scalars fill at most the inline slots, so the constraint of the
    // door (LadderCeiling) proves that entry_is_well_formed accepts each entry
    // of this family. fill_meta refuses each rank above the ceiling of
    // metas_are_well_formed, and it asserts that the ladder accepts each rank
    // that it keeps. The enumerators of each meta came through the decoders,
    // and the check at the start of this function refused each other meta.
    // The boxed fallback and the C ABI build entries from data with no
    // compile-time bound, and they keep the runtime walk through
    // validate_ffi_op.
    //
    // The schema hash is the one input that is an argument rather than a
    // constant, because one copy of this function serves each kernel of its
    // family. The door ends the process for a schema hash of zero, in each
    // build.
    // The build reads the parts of the Recording and writes no capture, so it
    // captures each part by value or by const reference.  The nest of the
    // Recording names the Vigil, and it is no such part.  The source keeps the
    // build, and a body of a lap that reaches it then reaches no writer.
    //
    // The marks of the front end go to the first op that reaches the Vigil
    // after them.  The op ran before this point, so each op that it ran
    // reached the Vigil first.  The build below can run twice for one op
    // (dispatch_built_op), so the take stays out of it.  An op of an iteration
    // that the recording leaves out gets no marks and no entry.
    CRUCIBLE_LET_ELSE(marks, vigil.take_entry_marks(nest.context()));
    // The tail goes to the Vigil first, and the door always calls its body,
    // so the dispatch below takes the tail.
    give_recorded_tail(nest.record_stack(), recording);
    crucible::with_recorded_source<Capacity>(
        recording.take_slots(), recording.seats.counts(),
        [&held = ::fixy::as_const(recording), schema_hash, op_flags, depth = nest.depth(),
         marks](crucible::TraceRing::Entry& built, ::fixy::View<const crucible::TensorMeta> inputs) noexcept {
            built.schema_hash = schema_hash;
            built.op_flags = op_flags;
            write_recorded_scalars(built, held);
            // The guard word reads the scalar slots and the counts, which
            // the door wrote, and the records of the inputs.  The records hold
            // the inputs as they were before the operation ran, and no
            // operation of the redispatch wrote them.
            built.shape_hash = compute_shape_hash(inputs, built, depth, marks, held.scalars.lists);
        },
        // dispatch_built_op takes the open nest of the operation, whose door
        // checked that this thread holds the producer claim of the Vigil.  Only
        // that door makes a nest, so a call with no check does not compile.
        // The dispatch builds the entry in the slot of the ring or of the
        // replay, so this frame holds no entry.  The body inlines, so the
        // dispatch inlines here.
        [&] [[gnu::always_inline]] (auto const& source) noexcept {
            const crucible::DispatchResult result = crucible::Vigil::dispatch_built_op(nest, source, scope_hash);
            // A region entry comes once for each iteration of a region, so
            // the read of the eager word is a cold call.
            if (result.enters_region()) [[unlikely]]
                observe_eager_numerics(vigil, nest.context());
        });
}

// The entry of a Recording whose slots do not hold each record of its operation:
// none for a refused operation, and the one of append_wide_entry for a wide one.
//
// A tensor that fill_meta refuses has no meta, so the operation stays out
// of the ring, as an operation that the trust ladder refuses.  This is the
// rank part and the enumerator part of the ladder on this path.
template <bool IsMutable, bool IsForeach, uint32_t Capacity, bool MayOverflow, class Home>
CRUCIBLE_COLD void append_rare_entry_(RecordedParts<Capacity, MayOverflow, Home> const& recording,
                                      crucible::SchemaHash schema_hash, EntryDispatchKeys dispatch_keys,
                                      crucible::VigilOpNest const& nest, crucible::ScopeHash scope_hash) noexcept {
    if constexpr (MayOverflow) {
        if (recording.each_tensor_description == TensorDescription::wide)
            append_wide_entry(schema_hash, entry_op_flags<IsMutable, IsForeach>(dispatch_keys), recording.scalars,
                              recording.seats.overflow(), nest, scope_hash);
    }
}

// The body of the function that record_kernel.h declares.  It holds only the test
// of the description, and the build goes to append_built_entry_ as a tail
// call with the same arguments.  So the refused operation returns with no frame,
// and the frame of the dispatch is the frame of the build alone.
template <bool IsMutable, bool IsForeach, uint32_t Capacity, bool MayOverflow, class Home>
void append_trace_entry(RecordedParts<Capacity, MayOverflow, Home>& recording, crucible::SchemaHash schema_hash,
                        EntryDispatchKeys dispatch_keys, crucible::VigilOpNest const& nest,
                        crucible::ScopeHash scope_hash) noexcept {
    if (recording.each_tensor_description != TensorDescription::described) [[unlikely]]
        return append_rare_entry_<IsMutable, IsForeach>(recording, schema_hash, dispatch_keys, nest, scope_hash);
    append_built_entry_<IsMutable, IsForeach>(recording, schema_hash, dispatch_keys, nest, scope_hash);
}

}  // namespace crucible::vessel
