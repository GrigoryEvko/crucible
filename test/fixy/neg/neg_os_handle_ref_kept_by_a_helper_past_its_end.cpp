// A helper stores the borrow of a Handle in a table, and the table is read
// after the end of the Handle.  The call gives the table a loan of the borrow,
// so the kind stale-borrow of the rule view-escape refuses the read.

#include <fixy/Core.h>
#include <fixy/os/Fs.h>

namespace fs = ::fixy::fs;

namespace {

using FileRef = fs::FileRef<fs::temporary_file_rights>;

struct KeptBorrow {
    ::fixy::Option<FileRef> borrow{};
};

void keep(KeptBorrow& kept, FileRef borrow) noexcept { kept.borrow = ::fixy::some(borrow); }

}  // namespace

int main() {
    KeptBorrow kept{};
    {
        fs::TemporaryFile const file{};
        keep(kept, file.ref());
    }
    return kept.borrow.is_some() ? 1 : 0;
}
