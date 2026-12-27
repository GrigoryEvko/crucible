// Two tags of arenas state each other as outlived_by, so each arena would outlive the
// other one.  The question names a third tag, which states both.  The check of its
// statements finds the cycle (check_statements_ of foundation/core/Life.h).

#include <foundation/Brand.h>
#include <foundation/core/Life.h>

struct SecondTag;
struct[[= ::foundation::brand::arena_family_brand{}]][[= ::foundation::brand::outlived_by<SecondTag>{}]]
    FirstTag final {};
struct[[= ::foundation::brand::arena_family_brand{}]][[= ::foundation::brand::outlived_by<FirstTag>{}]]
    SecondTag final {};
struct[[= ::foundation::brand::arena_family_brand{}]][[= ::foundation::brand::outlived_by<FirstTag>{}]]
      [[= ::foundation::brand::outlived_by<SecondTag>{}]] OutsideTag final {};

int main() { return ::foundation::core::Outlives<FirstTag, OutsideTag> ? 1 : 0; }
