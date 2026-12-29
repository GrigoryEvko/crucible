// A constructor writes a field only in its body, on one path.  So an object can
// leave the constructor with no value in the field, and GCC gives no warning.

namespace {

class Limit {
public:
    explicit Limit(int count) {
        if (count > 0) count_ = count;
    }
    [[nodiscard]] int count() const { return count_; }

private:
    int count_;
};

}  // namespace

int main() {
    Limit const limit{4};
    return limit.count() == 4 ? 0 : 1;
}
