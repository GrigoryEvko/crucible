// Negative-compile test.  This file must fail to compile.
//
// Violation: mint_validated_op with a temporary OpRecordBlock.
//
// The op keeps a View of the block.  A temporary block ends at the end of the
// full expression, and the op would then read records that no object holds.

#include <crucible/ValidatedOp.h>

int main() {
    const crucible::TraceRing::SealedEntry entry{::fixy::build_sealed, []() noexcept {
                                                     crucible::TraceRing::Entry built{};
                                                     built.schema_hash = crucible::SchemaHash{0x1234};
                                                     return built;
                                                 }};
    const auto op = crucible::mint_validated_op(
        crucible::validate_entry(crucible::mint_ffi_entry(entry)).expect("the trust ladder admits the entry"),
        crucible::OpRecordBlock{crucible::OpRecordBlock::Block{}, 0, 0});
    return op.is_some() ? 0 : 1;
}
