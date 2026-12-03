// A free function stores a Ref of its second argument into its first argument,
// and it gives back no result.  The first argument then borrows the second
// one.  The kind stale-borrow of the rule view-escape refuses a read of the
// holder after the end of the scope of the pool, because the Ref names dead
// stack storage.  The read stays out of line, so an optimized build sees no
// dangling pointer of its own, and the call of the read is the use that the
// plugin refuses.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace fc = ::foundation::core;

namespace {

struct Pool {
    int value = 7;
};

struct RefHolder {
    fc::Option<fc::Ref<Pool>> kept{};
};

void store_into(RefHolder& holder, Pool& pool CRUCIBLE_LIFETIMEBOUND) noexcept {
    holder.kept = fc::Option<fc::Ref<Pool>>::some(fc::erase_brand(fc::to(pool)));
}
void store_into(RefHolder& holder, Pool&& pool) = delete("a holder of a temporary pool reads an ended object");

[[gnu::noipa]] int read_kept(RefHolder const& holder) noexcept {
    return holder.kept.is_some_and([](fc::Ref<Pool> const& held) noexcept { return held->value == 7; }) ? 0 : 1;
}

}  // namespace

int main() {
    RefHolder holder{};
    {
        Pool pool{};
        store_into(holder, pool);
    }
    return read_kept(holder);
}
