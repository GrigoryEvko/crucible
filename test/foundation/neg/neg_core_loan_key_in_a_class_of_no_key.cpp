// A class that holds a key only for a key brand takes Unkeyed as its brand by
// default, as CyclicBuffer of fixy/CyclicBuffer.h does.  This file gives such
// a class a door that takes the key of its brand, and builds the class with
// the default brand.  LoanKey takes only a key brand, so the door of the class
// with the brand of no key does not compile.

#include <foundation/core/Frame.h>

template <class Brand = ::foundation::core::Unkeyed>
struct Ring {
    void open_with(::foundation::core::LoanKey<Brand>& key) noexcept { static_cast<void>(key); }
};

int main() { return static_cast<int>(sizeof(Ring<>)); }
