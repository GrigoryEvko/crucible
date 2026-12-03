// A slot of the computation cache lives as long as the process, so an insert
// takes only the Ref of a body of static storage, which carries
// StaticStorageBrand.  The Ref of a local body carries a different brand, so
// the insert of it does not compile.  With a plain Ref in the slot, the slot
// named the local body after its frame ended.

#include <crucible/cipher/ComputationCache.h>
#include <fixy/Core.h>

// The fixture defines the body that the header only declares.
namespace crucible::cipher {
struct CompiledBody {};
}  // namespace crucible::cipher

// The function of the key.  It stands outside the unnamed namespace, because a
// key refuses a function with internal linkage.
namespace neg_computation_cache_insert_of_a_local_body_functions {
inline void cacheable_fn(int) noexcept {}
}  // namespace neg_computation_cache_insert_of_a_local_body_functions

int main() {
    crucible::cipher::CompiledBody body{};
    crucible::cipher::insert_computation_cache<&neg_computation_cache_insert_of_a_local_body_functions::cacheable_fn,
                                               int>(::fixy::to(body));
    return 0;
}
