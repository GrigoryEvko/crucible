// window_at takes its offset and its count from the template, so the type of
// the View proves the window inside it with no check.  A window of three
// elements from the offset 3 of a View of five ends past the View, and the
// constraint refuses it at compile time.

#include <foundation/core/Array.h>

int main() {
    ::foundation::core::FixedArray<int, 5> const values{1, 2, 3, 4, 5};
    auto const tail = values.view().template window_at<3, 3>();
    return static_cast<int>(tail.size());
}
