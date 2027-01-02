// Negative-compile test.  This file must fail to compile.
//
// Violation: a function gives back an op whose record block is a local of the
// function.
//
// The op keeps a View of the block.  The block ends with the function, and the
// caller would then read records that no object holds.

#include <crucible/ValidatedOp.h>

namespace {

[[nodiscard]] ::fixy::Option<crucible::ValidatedOp> mint_op(crucible::TraceRing::SealedEntry const& entry
                                                            CRUCIBLE_LIFETIMEBOUND) noexcept {
    crucible::OpRecordBlock const records{crucible::OpRecordBlock::Block{}, 0, 0};
    return crucible::mint_validated_op(
        crucible::validate_entry(crucible::mint_ffi_entry(entry)).expect("the trust ladder admits the entry"), records);
}

}  // namespace

int main() {
    crucible::TraceRing::SealedEntry const entry{::fixy::build_sealed, []() noexcept {
                                                     crucible::TraceRing::Entry built{};
                                                     built.schema_hash = crucible::SchemaHash{0x1234};
                                                     return built;
                                                 }};
    return mint_op(entry).is_some() ? 0 : 1;
}
