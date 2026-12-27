// A tag of an arena states itself as outlived_by, so an arena of the tag would outlive
// itself.  The question names a second tag, because the order of a tag and itself reads no
// statement (check_statements_ of foundation/core/Life.h).

#include <foundation/Brand.h>
#include <foundation/core/Life.h>

using ::foundation::brand::arena_family_brand;
using ::foundation::brand::outlived_by;

struct[[= arena_family_brand{}]] OtherTag final {};
struct OwnTag;
struct[[= arena_family_brand{}]][[= outlived_by<OwnTag>{}]] OwnTag final {};

int main() { return ::foundation::core::Outlives<OtherTag, OwnTag> ? 1 : 0; }
