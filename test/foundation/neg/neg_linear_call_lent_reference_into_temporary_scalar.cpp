// A body takes two scalars by a reference to const and returns a reference to
// the larger one, as std::max does.  The caller passes two temporaries, which
// end with the full expression of the call, and stores the reference in an
// aggregate, so the warning dangling-reference of GCC gives nothing.  The
// body takes the scalars by a reference, so the result can name a temporary,
// and the lent door refuses the call.  Its deleted twin gives the reason.
#include <foundation/Linear.h>

namespace {
struct LargerOf {
    int const& operator()(int const& left, int const& right) const noexcept { return left < right ? right : left; }
};

struct Holder {
    int const& larger;
};
}  // namespace

int main() {
    Holder const holder{::foundation::linear::call_lent(LargerOf{}, 5, 7)};
    return holder.larger;
}
