// A choice under a Versioned sends the position of a branch, which a new place
// of the branch changes between two versions, so the gate refuses it (rule 2
// of the section on versions of fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

using Proto =
    s::Versioned<s::Versions{.oldest = 1, .current = 2}, s::Select<s::Send<int, s::End>, s::Send<bool, s::End>>>;

int main() {
    s::ensure_versions_well_formed<Proto>();
    return 0;
}
