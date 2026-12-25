// Negative-compile test. This file must fail to compile.
//
// A door that runs its body past the end of the frame of the call refuses a
// body that holds a value of a scope brand (rule 4 of foundation/Closure.h).  An
// index of a branded view holds no borrow, but its brand tells that the index is
// below the count of the view of one call, and the body runs after that call.

#include <foundation/Closure.h>

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>

namespace {

inline constexpr ::foundation::closure::DoorPolicy escaping_policy{::foundation::closure::Crossing::Escapes,
                                                                   ::foundation::closure::QttGrade::One,
                                                                   ::foundation::closure::BodyStores::ReachesNoCaller};

template <class Body>
bool run_later(Body const& body) noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, escaping_policy, "run_later");
    static_assert(verdict.is_admitted(), verdict);
    return body();
}

template <class Index>
struct ReadsIndex {
    Index position;
    [[nodiscard]] bool operator()() const noexcept { return position.raw() == 1; }
};

}  // namespace

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    bool const has_run = ::foundation::core::mint_branded_scope(values.view(), [](auto view) noexcept {
        auto const position = view.index(1).expect("the view holds four elements");
        return run_later(ReadsIndex<decltype(view.index(1).expect("the view holds four elements"))>{position});
    });
    return has_run ? 0 : 1;
}
