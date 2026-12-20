// The key of a host root carries the rights of that root in each set (the root
// set of fixy/os/Fs.h): proc holds the rights of a reader.  A key of proc
// with the rights to create and to remove is refused.

#include <fixy/os/Fs.h>

int main() {
    [[maybe_unused]] auto const key =
        fixy::fs::RootKey<fixy::fs::directory_rights>::of_host<foundation::os::HostRoot::proc>();
    return 0;
}
