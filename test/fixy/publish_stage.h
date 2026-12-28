#pragma once

// The proof of a publish stage for the tests of fixy/handle/Published.h.  It has the
// form of the proof of a real stage: a token of one thread that no caller builds, that
// does not copy or move, and that names the type which its stage publishes.  Only the
// door open() makes one, as a real stage makes its proof only on its own thread.

#include <foundation/Transfer.h>

namespace crucible_test {

template <class T>
class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] PublishStage final {
    constexpr PublishStage() noexcept {}

public:
    using published_type = T;

    PublishStage(PublishStage const&) = delete("the proof of a stage stays on the thread of its stage");
    PublishStage(PublishStage&&) = delete("the proof of a stage stays on the thread of its stage");
    PublishStage& operator=(PublishStage const&) = delete("the proof of a stage stays on the thread of its stage");
    PublishStage& operator=(PublishStage&&) = delete("the proof of a stage stays on the thread of its stage");
    constexpr ~PublishStage() {}

    [[nodiscard]] static constexpr PublishStage open() noexcept { return PublishStage{}; }
};

}  // namespace crucible_test
