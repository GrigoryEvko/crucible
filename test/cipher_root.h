#pragma once

// The open of a store of a test at the path of its root.  A plan of a set of
// the test holds the root as a made root (add_made of fixy/os/Fs.h), so the
// mint of the set makes each missing part of it, and the store opens the
// number of the root.  The store holds a duplicate of that number and of the
// number of the proc root, so the set ends at the end of the open.

#include <crucible/Cipher.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <foundation/os/RootSet.h>

namespace crucible::test {

// The store at the absolute path text root, or the reason that it does not
// open.  Each root of a test is an absolute path with no ".." part that fits
// a root of a set, so a root text past those checks ends the process.
template <class Ctx>
[[nodiscard]] CipherOpenResult open_cipher_at(Ctx const& ctx, ::foundation::effects::Alloc allocation,
                                              ::fixy::TextView root) {
    ::fixy::fs::RootPlan plan{};
    Cipher::RootKey const key =
        plan.add_made<::fixy::fs::directory_rights>(
                ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(root))
                    .expect("a root of a test is an absolute path with no .. part"))
            .expect("a root of a test fits a root of a set");
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(ctx, plan);
    return Cipher::open(ctx, allocation, roots.ref(), key);
}

}  // namespace crucible::test
