// Negative-compile test. This file must fail to compile.
//
// The end of a batch fences the stores of its scope.  A batch that moves out
// of the scope would leave the stores there with no fence.
//
// Expected diagnostic: the deleted copy names the reason.

#include <foundation/core/MemoryRuns.h>

#include <utility>

inline void move_the_batch_out(::foundation::os::StreamBatch& batch) noexcept {
    ::foundation::os::StreamBatch const outside{std::move(batch)};
}

int main() {}
