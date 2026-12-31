// Negative-compile test. This file must fail to compile.
//
// append_with builds an element in place, so an element needs no move.  A
// CallRef borrows a callable of the frame that builds it, and a list can outlive
// that frame, so a list holds no CallRef.
//
// Expected diagnostic: the constraints of StorableObject are not satisfied.

#include <foundation/core/CallRef.h>
#include <foundation/core/SegmentList.h>

using Call = ::foundation::core::CallRef<int(int) noexcept>;

int main() { return sizeof(::foundation::core::SegmentList<Call>) > 0 ? 0 : 1; }
