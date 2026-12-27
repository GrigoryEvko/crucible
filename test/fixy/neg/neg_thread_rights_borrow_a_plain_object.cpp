// Negative compile test.  This file must fail to compile.
//
// A right holds a borrow of a plain int of its caller, and its consumer writes that int.  The
// threads of run_beside_rights would write it at the same time.
//
// Expected diagnostic: the deleted overload of the door, whose reason names SendableBeside.

#include <fixy/Core.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/ByteSeal.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

#include <utility>

class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] CountingRight final {
    int& count_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    constexpr explicit CountingRight(int& count) noexcept : count_{count} {}
    CountingRight(CountingRight const&) = delete("one right");
    CountingRight& operator=(CountingRight const&) = delete("one right");
    constexpr CountingRight(CountingRight&&) noexcept = default;
    CountingRight& operator=(CountingRight&&) = delete("one right");
    ~CountingRight() = default;

    ::foundation::EndProof<CountingRight> count() && noexcept {
        ++count_;
        return {};
    }
};

int main() {
    namespace eff = ::foundation::effects;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    ::fixy::FixedList<CountingRight, 2> rights{};
    auto body = [](::fixy::thread::BesideIndex, CountingRight right, auto const&) noexcept {
        return std::move(right).count();
    };
    static_cast<void>(::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(rights), body,
                                                        []() noexcept {}));
    return 0;
}
