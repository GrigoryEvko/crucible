// The compile-time checks of fixy/os/Btf.h.

#include <fixy/os/Btf.h>

namespace fixy::btf {

// Named records lend their bytes, and temporary records do not, because they
// own the storage of the bytes.
template <class Owner>
concept LendsBytes = requires { std::declval<Owner>().bytes(); };
static_assert(LendsBytes<TypeRecords const&> && !LendsBytes<TypeRecords>);

}  // namespace fixy::btf
