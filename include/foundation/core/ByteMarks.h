#pragma once

// The marks that tell the record of the bytes of a type what reflection cannot
// see (foundation/core/ByteFacts.h).
//
// Each mark is an annotation of one class template of the base, so a class of
// the product states none of them.  The answer for one specialization follows
// from its type arguments.  The header holds only the marks, so the class that
// carries one includes no reader of it.

namespace foundation::core {

// The mark of the carrier of a source, such as Tagged of fixy/Tagged.h.  The
// carrier computes IsOutside from the tag of the source that its type argument
// names:
//
//     class [[= ::foundation::core::outside_when<is_outside_tag<Tag>>{}]] Tagged;
//
// So the source of a value follows from its type.  With true, the bytes of the
// value come from outside the process and no check has passed them.  A class
// outside the base that carries the mark stops the build when its record is
// read, because its author would state the source by hand.
template <bool IsOutside>
struct outside_when final {};

// The mark of a class of the base whose bytes only fill a union: a shorter
// alternative stands over them, and they name the bytes after it, such as
// ZeroWords of foundation/core/Choice.h.
struct fills_union final {};

// The mark of a union of the base that holds the slots of some elements, such as
// ListSlots of foundation/core/List.h.  The count of its holder tells which
// slots hold an element, so the union needs no tag.  The record of the holder
// checks the statement: the holder is a class of the base, and an unsigned
// member of it can count each slot.  Each other holder stops the build, and so
// does a union outside the base with the mark.
struct counted_slots final {};

}  // namespace foundation::core
