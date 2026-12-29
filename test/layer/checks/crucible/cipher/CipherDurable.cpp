// The compile-time checks of crucible/cipher/CipherDurable.h.

#include <crucible/cipher/CipherDurable.h>

namespace crucible::cipher::durable::detail::durable_surface_invariants {

static_assert(DurableStance<warm_writer_stance>);
static_assert(DurableStance<cold_writer_stance>);
static_assert(DurableStance<head_advance_stance>);

static_assert(std::is_same_v<cold_writer_stance::commit_type, atomicity::Rename>,
              "cold_writer_stance must commit with Rename, so that a cold commit replaces an existing target.");
static_assert(std::is_same_v<warm_writer_stance::commit_type, atomicity::RenameAt2NoReplace>);
static_assert(std::is_same_v<head_advance_stance::commit_type, atomicity::Rename>,
              "head_advance_stance must commit with Rename, so that a commit moves an existing HEAD.");

// A stance with no commit, or with a commit that is no commit of a durable
// file, is not a stance.
struct NoCommit final {};
struct NoneCommit final {
    using commit_type = atomicity::None;
};
static_assert(!DurableStance<NoCommit>);
static_assert(!DurableStance<NoneCommit>);

using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
using IoOnlyCtx = eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO>>;

// The gate is the gate of the durable file: a context with IO and Block, and
// a directory with the rights of each step of the durable file.
static_assert(CtxFitsDurableWriterAt<IoBlockCtx, ::fixy::fs::directory_rights, warm_writer_stance>);
static_assert(CtxFitsDurableWriterAt<IoBlockCtx, ::fixy::fs::directory_rights, cold_writer_stance>);
static_assert(CtxFitsDurableWriterAt<IoBlockCtx, ::fixy::fs::directory_rights, head_advance_stance>);
static_assert(!CtxFitsDurableWriterAt<IoOnlyCtx, ::fixy::fs::directory_rights, warm_writer_stance>,
              "a context without Block cannot open.");
static_assert(!CtxFitsDurableWriterAt<IoBlockCtx, ::fixy::os::RightSet::sync, cold_writer_stance>,
              "a directory with the sync right alone cannot hold a new file.");

// A writer is the open durable file of its stance, so it takes a write and
// no commit.
static_assert(std::is_same_v<StanceFile<cold_writer_stance>,
                             ::fixy::fs::DurableFile<::fixy::fs::durable_state::Open, atomicity::Rename>>);

}  // namespace crucible::cipher::durable::detail::durable_surface_invariants
