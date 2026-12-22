#pragma once

// What a lock-free ring can carry.
//
// A ring cell is written by one thread and read by another with no lock
// between them, so the copy into and out of the cell must be a plain
// byte copy: anything that runs a constructor or a destructor at those
// points would run it against a cell the other side may already be
// looking at.  A cell is overwritten in place and never destroyed, so a type
// that owns anything would leak once per slot per lap.
//
// A value can hold an address, such as the word of a Box
// (fixy/concurrent/PermissionedBoxChannel.h).  The invariant of a ring covers
// it: a push gives the value up, and one pop takes it, so one side holds the
// address at each time.  So the gate is RingCellValue of
// foundation/core/RingCells.h, which admits an address and a signal with no
// byte, and refuses a secret, a class with no copy and a byte with no name.
//
// SpscRing.h and MpscRing.h both constrain their cells with this one
// concept.  Two names for one rule read as two rules, so the rule has
// one name.

#include <foundation/core/RingCells.h>

namespace fixy::concurrent {

template <typename T>
concept RingValue = ::foundation::core::RingCellValue<T>;

}  // namespace fixy::concurrent
