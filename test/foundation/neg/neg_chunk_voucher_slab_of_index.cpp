// Negative-compile test.  This file must fail to compile.
//
// The voucher of the records of a window gives the Built of a slab record
// from the Built of the record of its chunk, whose built units hold the bit
// of the unit.  A raw index of a chunk proves no build, so the voucher does
// not take one.
//
// Expected diagnostic: no conversion from a ChunkIndex to a ChunkBuilt.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Metadata.h>

int main() {
    namespace alloc = ::foundation::alloc;
    alloc::UnitIndex const unit{::foundation::core::StaticIndex<0>{}};
    return alloc::ChunkVoucher::slab_of(alloc::ChunkView{}, alloc::ChunkIndex{0}, unit).is_some() ? 1 : 0;
}
