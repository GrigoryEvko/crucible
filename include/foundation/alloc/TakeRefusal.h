#pragma once

// The reason that the allocator of the base gives no block: the part of the
// allocator that refused, and the error (the refused takes).
//
//   TakePart                  the part that refused
//   TakeRefusal               the part, with the error of the kernel or of the
//                             C library
//   alloc_error_of(refusal)   the AllocError that a door that can fail gives
//                             to its caller (foundation/alloc/Layout.h)
//   refusal_text_of(refusal)  the text of the refusal with its remedy
//   die_take_refused(refusal) ends the process with that text
//
// Refused takes
//   A take of a block can need a new part of the allocator: the root, a heap
//   for the thread, a chunk of the window, or a span.  The kernel or the C
//   library can refuse each one, and two parts have a fixed size that a
//   process can use up.  Each cold body of the allocator gives such a refusal
//   to its caller as a TakeRefusal.  The door of the take then chooses:
//     - A plain take ends the process with the text of the refusal.
//     - A take that can fail gives the AllocError of the refusal.
//   No cold body of a take ends the process at a refusal itself.
//
// State after a refusal
//   A refused take leaves no half-built part.  Each body asks the kernel for
//   the memory of a part before it claims the part, so a refusal claims
//   nothing (the order of a claim of foundation/alloc/RecordTable.h).  The
//   root holds its new parts in local owners until the last one succeeds.  So
//   the next take asks for the same part again, and it succeeds when the
//   process has the room.
//
//   A release takes no part of this path.  It has no way to give an error, so
//   a release whose thread gets no heap goes on with none (release_with_a_claim_
//   of foundation/alloc/HeapState.h).
//
// This header is in the layer F0_doors of utils/rule-table.txt.
// src/foundation/alloc/Root.cpp holds the texts.

#include <foundation/Platform.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The part of the allocator that refused a take (the refused takes).
enum class TakePart : std::uint8_t {
    // The parts of the start of the root (foundation/alloc/Root.h).
    fork_handlers,
    window,
    heap_table,
    span_registry,
    envelope_table,
    fork_canary,
    // The hook that ends the heap of a foreign thread.
    thread_exit_hook,
    // A live thread holds each heap of the heap table.
    heap_table_full,
    // The memory of the state of one more heap.
    heap_memory,
    // A claim took each chunk of the window.
    window_full,
    // The memory of a chunk, and the memory of its records.
    chunk_memory,
    chunk_records,
    // The memory of a span or its record, and the table that names the spans
    // (foundation/alloc/Spans.h).
    span_memory,
    span_table,
};

// The refusal of a take: the part, and the error of the kernel or of the C
// library.  A part with a fixed size that is used up has the error enomem.
struct TakeRefusal final {
    TakePart part = TakePart::chunk_memory;
    ::foundation::os::Errno error = ::foundation::os::Errno::enomem;
};

// The AllocError of a refusal, for the caller of a door that can fail.  The
// caller reads what it can do: end mappings or raise a limit for the parts of
// the root, end threads for a full heap table, give blocks back for a full
// window, and wait for memory for the rest.  Complexity: O(1).
[[nodiscard]] constexpr AllocError alloc_error_of(TakeRefusal refusal) noexcept {
    switch (refusal.part) {
        case TakePart::fork_handlers:
        case TakePart::window:
        case TakePart::heap_table:
        case TakePart::span_registry:
        case TakePart::envelope_table:
        case TakePart::fork_canary:
            return AllocError::root_refused;
        case TakePart::heap_table_full:
            return AllocError::heap_table_full;
        case TakePart::window_full:
            return AllocError::window_full;
        case TakePart::span_table:
            return AllocError::span_table_refused;
        case TakePart::thread_exit_hook:
        case TakePart::heap_memory:
        case TakePart::chunk_memory:
        case TakePart::chunk_records:
        case TakePart::span_memory:
            return AllocError::out_of_memory;
        default:
            break;
    }
    ::foundation::core::unreachable();
}

// The most characters of the text of a refusal.
inline constexpr std::size_t kRefusalTextBytes = 384;

using RefusalText = ::foundation::core::FixedText<kRefusalTextBytes>;

// The text of the refusal: the part, the error and the remedy.  It starts
// with a lowercase word, so a door writes its own words before it.
[[nodiscard, gnu::cold, gnu::noinline]] RefusalText refusal_text_of(TakeRefusal refusal) noexcept;

// Ends the process with the text of the refusal, for a plain take of the
// engine.
[[noreturn, gnu::cold, gnu::noinline]] void die_take_refused(TakeRefusal refusal) noexcept;

}  // namespace foundation::alloc
