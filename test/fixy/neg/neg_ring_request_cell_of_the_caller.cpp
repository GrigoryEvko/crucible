// Negative-compile test.  This file must fail to compile.
//
// The cell of a request is a class of the caller, which says that each request ended.  A wait would then
// give the buffer back while the kernel still writes it (CellOfARequest of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the class is no specialization of CompletionCell.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Io.h>
#include <foundation/Pinned.h>

class EagerCell final : public ::foundation::Pinned<EagerCell> {
public:
    using policy_type = ::fixy::concurrent::SpinFor<::fixy::concurrent::SpinTime{}>;
    using value_type = ::fixy::io::TransferEnd;

    [[nodiscard]] bool is_full() const noexcept { return true; }
};

void take_source(fixy::concurrent::CompletionSource<EagerCell> const& source) noexcept;

int main() { return 0; }
