// V301: hot x a fence at or above SeqCst.
//
// A sequentially consistent fence drains the store buffer, which is
// ~30 ns on x86 — the whole of a hot-path budget spent on one
// instruction.  The discipline of misc/GUIDE.md section IX is acquire and release only on
// the hot path, and that is what this rule holds.
//
// The predicate is "at or above SeqCst", so FullFence trips it too.  The
// pack uses seq_cst rather than full_fence so the boundary itself is
// what the fixture exercises.

#include <fixy/Fn.h>

#include <concepts>

// The tag has external linkage.  An atom whose argument has internal
// linkage has no stable identity, and the gate refuses it at tier 2.
namespace fixture {

struct ring_index_proved final {
    constexpr bool operator()(std::same_as<int> auto index) const noexcept { return index >= 0; }
};

}  // namespace fixture

int main() {
    [[maybe_unused]] ::fixy::fn<int, ::fixy::atom::regime::hot, ::fixy::atom::barrier::seq_cst,
                                ::fixy::atom::cost_constant, ::fixy::atom::refined_with<fixture::ring_index_proved>>
        refused{};
    return 0;
}
