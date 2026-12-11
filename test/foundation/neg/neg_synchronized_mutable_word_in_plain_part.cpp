// Negative-compile test. This file must fail to compile.
//
// A const door of a class that states synchronized{} counts as safe, because
// it writes only mutable members.  A mutable member two levels down in a plain
// private part is such a write too, and two threads cannot write it.  So two
// threads that call the const door race on it.  The class holds one field, as
// a cell does, but it has no proof_type that states thread_bound{}, so it is
// no cell of one proven value, and the check refuses the part (the plain state
// of a synchronized class of foundation/Transfer.h).
//
// Expected diagnostic: a plain private part holds a mutable member that two
// threads cannot write, and the diagnostic names the part holder_.

#include <foundation/Transfer.h>

namespace {

struct Cached {
    mutable int last = 0;
};

struct Holder {
    Cached cached{};
};

class[[= ::foundation::transfer::synchronized{}]] CachedOnce {
public:
    CachedOnce() = default;
    CachedOnce(CachedOnce const&) = delete("a value of two threads does not copy");
    CachedOnce& operator=(CachedOnce const&) = delete("a value of two threads does not copy");

    [[nodiscard]] int read() const noexcept { return ++holder_.cached.last; }

private:
    Holder holder_{};
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<CachedOnce>);

int main() { return 0; }
