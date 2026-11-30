// A Ref of a LoanKey would keep a borrow of the key in a field that outlives
// the frame that lent the key, such as a member of an owner that a body
// reaches.  Ref refuses a key of each brand as its object.

#include <foundation/core/Frame.h>
#include <foundation/core/Ref.h>

struct KeptBrand final {};
struct FrameBrand final {};

int main() {
    return static_cast<int>(sizeof(::foundation::core::Ref<::foundation::core::LoanKey<KeptBrand> const, FrameBrand>));
}
