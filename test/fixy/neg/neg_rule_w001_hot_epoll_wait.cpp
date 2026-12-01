// W001: hot x a kernel wait, stated as a wait on a descriptor.
//
// epoll_wait parks the caller until a descriptor is ready or the timeout
// expires.  fixy/atoms/Syscall.h files it in the ThreadSync family, and
// that family lifts to Row<Block>.  W001 reads the row of the binding, so
// it refuses the call although the pack states no wait strategy.  Section IX
// of misc/GUIDE.md lists poll and epoll_wait among the waits that the hot path bans.
//
// The cost and refinement atoms are in the pack so that the fixture trips
// W001 alone.  The row holds Block and no IO, so H003 stands down.

#include <fixy/Fn.h>
#include <fixy/atoms/Syscall.h>

#include <concepts>

// The tag has external linkage.  An atom whose argument has internal
// linkage has no stable identity, and the gate refuses it at tier 2.
namespace fixture {

struct ready_count_proved final {
    constexpr bool operator()(std::same_as<int> auto count) const noexcept { return count >= 0; }
};

}  // namespace fixture

int main() {
    [[maybe_unused]] ::fixy::fn<
        int, ::fixy::atom::regime::hot, ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::epoll_wait>,
        ::fixy::atom::cost_constant, ::fixy::atom::refined_with<fixture::ready_count_proved>> refused{};
    return 0;
}
