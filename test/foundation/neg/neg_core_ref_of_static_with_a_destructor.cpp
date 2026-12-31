// An object with a destructor ends at the exit of the process, while a detached thread
// can still read it.  So the door of the objects of the process refuses it, and the text
// of the refusal names the two holders that never end their object.

#include <foundation/core/Ref.h>

namespace {

struct Ledger final {
    int balance = 7;

    ~Ledger() { balance = 0; }
};

constinit Ledger ledger{};

}  // namespace

int main() { return foundation::core::ref_of_static<^^ledger>()->balance; }
