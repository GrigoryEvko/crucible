// A static reference bound to a parameter.  The first call binds the
// reference to the object of its caller, and a later call reads that object
// after its end.  The store walk of the rule view-escape refuses a store into
// an object of static storage of a borrow of an object of the caller.

namespace {

struct Counter {
    int count = 0;
};

[[gnu::noinline]] int read_count(Counter& counter) noexcept {
    static Counter const& alias = counter;
    return alias.count;
}

[[gnu::noinline]] int call_once() noexcept {
    Counter counter{7};
    return read_count(counter);
}

}  // namespace

int main() { return call_once() + call_once() == 14 ? 0 : 1; }
