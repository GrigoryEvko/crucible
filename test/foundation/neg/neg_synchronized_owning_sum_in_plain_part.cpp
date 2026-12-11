// Negative-compile test. This file must fail to compile.
//
// A const door of a class that states synchronized{} counts as safe, because
// it writes only mutable members.  A borrow match of an owning sum in a plain
// private part writes the plain lend count of the sum, which is a mutable
// member that two threads cannot write.  So two threads that call the const
// door race on the count.  The class holds one field, as a cell does, but it
// has no proof_type that states thread_bound{}, so it is no cell of one
// proven value, and the check refuses the part (the plain state of a
// synchronized class of foundation/Transfer.h).
//
// Expected diagnostic: a plain private part holds a mutable member that two
// threads cannot write, and the diagnostic names the part held_.

#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>

namespace {

// A payload with a destructor, so an Option of it is an owning sum.
struct Held {
    int value = 0;
    ~Held() {}
};

class[[= ::foundation::transfer::synchronized{}]] HeldOnce {
public:
    HeldOnce() = default;
    HeldOnce(HeldOnce const&) = delete("a value of two threads does not copy");
    HeldOnce& operator=(HeldOnce const&) = delete("a value of two threads does not copy");

    [[nodiscard]] bool is_positive() const noexcept {
        return held_.is_some_and([](Held const& found) noexcept { return found.value > 0; });
    }

private:
    ::foundation::core::Option<Held> held_{};
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<HeldOnce>);

int main() { return 0; }
