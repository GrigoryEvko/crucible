// Negative compile test.  This file must fail to compile.
//
// The body of a stage states that its thread keeps the CPUs of its starter, and the
// reason holds only spaces.  A reader then cannot see why the stage has no place of
// its own, so the statement stops at its reason, with no use of the body.
//
// Expected diagnostic: the check of the reason calls a function that is not
// constexpr.

#include <fixy/concurrent/StageShape.h>

namespace {

struct Consumer {
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept { return {}; }
};

struct Producer {
    [[nodiscard]] bool try_push(int const&) noexcept { return false; }
};

[[= fixy::concurrent::keeps_cpus_of_starter{"  "}]] [[maybe_unused]] void body(Consumer&&, Producer&&) noexcept {}

}  // namespace

int main() { return 0; }
