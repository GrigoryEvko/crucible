// A member function stores a Ref of its argument into a member of its holder,
// and it gives back no result.  The holder then borrows the argument.  The kind
// stale-borrow of the rule view-escape refuses a read of the holder after the
// end of the scope of the argument, because the Ref names dead stack storage.
// The read stays out of line, so an optimized build sees no dangling pointer of
// its own, and the call of the read is the use that the plugin refuses.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace fc = ::foundation::core;

struct Pool {
    int value = 7;
};

struct Holder {
    fc::Option<fc::Ref<Pool>> kept{};

    void take(Pool& pool CRUCIBLE_LIFETIMEBOUND) noexcept {
        kept = fc::Option<fc::Ref<Pool>>::some(fc::erase_brand(fc::to(pool)));
    }
    void take(Pool&& pool) = delete("a holder of a temporary pool reads an ended object");
};

namespace {

[[gnu::noipa]] int read_kept(Holder const& holder) noexcept {
    return holder.kept.is_some_and([](fc::Ref<Pool> const& held) noexcept { return held->value == 7; }) ? 0 : 1;
}

}  // namespace

int main() {
    Holder holder{};
    {
        Pool pool{};
        holder.take(pool);
    }
    return read_kept(holder);
}
