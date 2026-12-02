// A static closure that captures a parameter by reference.  The first call
// binds the closure to the object of its caller, and a later call reads that
// object after its end.  The store walk of the rule view-escape refuses a
// store into an object of static storage of a borrow of an object of the
// caller.

namespace {

struct Counter {
    int count = 0;
};

[[gnu::noinline]] int read_count(Counter& counter) noexcept {
    static auto const look = [&counter]() noexcept { return counter.count; };
    return look();
}

[[gnu::noinline]] int call_once() noexcept {
    Counter counter{7};
    return read_count(counter);
}

}  // namespace

int main() { return call_once() + call_once() == 14 ? 0 : 1; }
