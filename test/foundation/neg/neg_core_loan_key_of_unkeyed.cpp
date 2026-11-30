// A loan key opens the frames of the owners of one key brand.  Unkeyed is the
// brand of no key, and no owner opens a frame with it.  This file names a
// key of Unkeyed in the parameter of a helper, as a helper for an owner with
// no key would.  LoanKey takes only a key brand, so the parameter does not
// compile.

#include <foundation/core/Frame.h>

namespace core = ::foundation::core;

[[maybe_unused]] static void open_with(core::LoanKey<core::Unkeyed>& key) noexcept { static_cast<void>(key); }

int main() { return 0; }
