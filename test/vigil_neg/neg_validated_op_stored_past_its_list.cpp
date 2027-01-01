// Negative-compile test.  This file must fail to compile.
//
// Violation: a function stores an op into an object of its caller, and the
// sealed list of the op is a local of the function.
//
// The op keeps a View of the list.  The list ends with the function, and the
// object of the caller would then name records that no object holds.

#include <crucible/ValidatedOp.h>

namespace {

void store_op(::fixy::Option<crucible::ValidatedOp>& kept, crucible::TraceRing::SealedEntry const& entry) noexcept {
    crucible::SealedRecords<1> const records{::fixy::FixedList<crucible::TensorMeta, 1>{}};
    kept = crucible::mint_validated_op(
        crucible::validate_entry(crucible::mint_ffi_entry(entry)).expect("the trust ladder admits the entry"), records);
}

}  // namespace

int main() {
    crucible::TraceRing::SealedEntry const entry{::fixy::build_sealed, []() noexcept {
                                                     crucible::TraceRing::Entry built{};
                                                     built.schema_hash = crucible::SchemaHash{0x1234};
                                                     return built;
                                                 }};
    ::fixy::Option<crucible::ValidatedOp> kept{::fixy::none};
    store_op(kept, entry);
    return kept.is_some() ? 0 : 1;
}
