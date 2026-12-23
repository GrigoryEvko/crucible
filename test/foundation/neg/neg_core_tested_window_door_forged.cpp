// A unit that is not a lend of tested windows, such as a door of another owner of
// the base or a file of src/, calls the door of a tested window to start objects
// over any bytes and make their View with no test.  The lends of the two forms of
// the windows are the friends of the door, so its member is private here.

#include <foundation/AlignedBytes.h>

int main() {
    namespace core = ::foundation::core;
    constexpr ::foundation::ByteWindow window{core::side_as<core::side::WindowStart>(core::ByteCount{0}),
                                              core::side_as<core::side::WindowLength>(core::ByteCount{16})};
    static_cast<void>(core::TestedWindowDoor::started_run_<int>(static_cast<std::uint8_t*>(nullptr), window));
    return 0;
}
