// Negative-compile test.  This file must fail to compile.
//
// This unit defines Vigil::rollback, so the body below stands in a member of
// the Vigil.  It stops the replay with the proof of the record path
// (RecordProof of crucible/ForegroundCtx.h).  The same claim makes that proof
// from the same context, but its role is the producer of the trace ring and
// of the metadata log.  The write of the mode takes the proof of its own
// role, and no proof converts to one of another role.

#include <crucible/ForegroundCtx.h>
#include <crucible/Vigil.h>

namespace crucible {

bool Vigil::rollback() {
    VigilFgCtx const fg = mint_producer_context();
    replay_.deactivate(producer_claim_.prove_sole_writer<RecordProducerRole>(fg));
    return false;
}

}  // namespace crucible
