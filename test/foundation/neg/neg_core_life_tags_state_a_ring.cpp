// Three tags of arenas state each other in a ring, and no two of them state each other
// directly.  The check follows the chain of the statements, so it finds the way back to the
// first tag (check_statements_ of foundation/core/Life.h).

#include <foundation/Brand.h>
#include <foundation/core/Life.h>

using ::foundation::brand::arena_family_brand;
using ::foundation::brand::outlived_by;

struct ThirdTag;
struct[[= arena_family_brand{}]][[= outlived_by<ThirdTag>{}]] FirstTag final {};
struct[[= arena_family_brand{}]][[= outlived_by<FirstTag>{}]] SecondTag final {};
struct[[= arena_family_brand{}]][[= outlived_by<SecondTag>{}]] ThirdTag final {};

int main() { return ::foundation::core::Outlives<FirstTag, SecondTag> ? 1 : 0; }
