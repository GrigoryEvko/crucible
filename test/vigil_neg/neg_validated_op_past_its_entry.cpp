// Negative-compile test.  This file must fail to compile.
//
// Violation: a function gives back an op whose sealed entry is a local of the
// function.
//
// The op keeps a Ref of the entry.  The entry ends with the function, and the
// caller would then read the fields of an entry that no object holds.

#include <crucible/ValidatedOp.h>

namespace {

[[nodiscard]] ::fixy::Option<crucible::ValidatedOp> mint_op() noexcept {
    crucible::TraceRing::SealedEntry const entry{::fixy::build_sealed, []() noexcept {
                                                     crucible::TraceRing::Entry built{};
                                                     built.schema_hash = crucible::SchemaHash{0x1234};
                                                     return built;
                                                 }};
    return crucible::mint_validated_op(
        crucible::validate_entry(crucible::mint_ffi_entry(entry)).expect("the trust ladder admits the entry"));
}

}  // namespace

int main() { return mint_op().is_some() ? 0 : 1; }
