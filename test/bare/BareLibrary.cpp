// The part of a C library that a program of the base needs (test/bare/BareLibrary.h).
//
// Parts of the unit
//   The region holds what has the form of a C library or of the kernel: the symbols with C types, the assembly, and
//   functions of one return that hand a value over, such as a word at an address.  Each loop and each decision is
//   in a function of base types behind the region.  Such a function names a place in memory by its address.
//
// Canary
//   The unit compiles with no canary (test/bare/CMakeLists.txt), because its first functions run before the thread
//   pointer has a value.  They call only inline functions of the base, and the attribute flatten puts the code of
//   those into the caller.  So no copy of them from a unit with canaries runs there.

#include "BareLibrary.h"

#include <foundation/Quarantine.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/os/Elf.h>
#include <foundation/os/Errno.h>
#include <foundation/os/ThreadExit.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::bare {

namespace {

using ::foundation::os::elf::ProgramHeader;

// The block of the one thread: its thread storage, and on x86-64 its record.
constexpr std::uint64_t kBlockBytes = 8192;
constexpr std::uint64_t kMostAlignment = 64;
struct alignas(kMostAlignment) ThreadBlock final {
    ::foundation::core::FixedArray<std::uint8_t, kBlockBytes> bytes{};
};
constinit ThreadBlock thread_block{};

// What the kernel gave at the start.
constinit std::uint64_t first_argument = 0;
constinit std::uint64_t count_of_arguments = 0;
constinit RandomWords random_of_kernel{};
constinit ThreadStorage storage_of_start{};
#if defined(__aarch64__)
constinit std::uint64_t pointer_guard_word = 0;
#endif

// The word of errno of the thread.
constinit thread_local int error_word = 0;

// The address of the destructor of the one key of the base, and the value of the thread.
constinit std::uint64_t destructor_of_key = 0;
constinit thread_local std::uint64_t value_of_key = 0;

[[nodiscard]] int take_key(unsigned int& key, std::uint64_t destructor) noexcept;
[[nodiscard]] int set_value_of_key(std::uint64_t value) noexcept;

}  // namespace

}  // namespace crucible::test::bare

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[program-entry]: the kernel gives the start of a process as raw words on its stack, and the symbols of a C library have C types")

extern "C" {

using StartFunction = void (*)(int, char**, char**);

// The bounds of the start functions, which the linker gives.
[[gnu::visibility("hidden")]] extern StartFunction const __preinit_array_start[];
[[gnu::visibility("hidden")]] extern StartFunction const __preinit_array_end[];
[[gnu::visibility("hidden")]] extern StartFunction const __init_array_start[];
[[gnu::visibility("hidden")]] extern StartFunction const __init_array_end[];

// The first byte of the program in memory, and its dynamic section, which the linker gives.
[[gnu::visibility("hidden")]] extern char const __ehdr_start[];
[[gnu::visibility("hidden")]] extern char const _DYNAMIC[];

// The functions of the assembly below, which hold no canary:
//   crucible_issue_bare                one system call, with its raw answer
//   crucible_take_thread_pointer       the change of the thread pointer, with the answer of the kernel or zero
//   crucible_read_at_thread_pointer    a word behind the thread pointer, on x86-64
//   crucible_call_bare                 the call of a function at an address, whose answer has a meaning only when
//                                      that function gives one
long crucible_issue_bare(long number, std::uint64_t first, std::uint64_t second, std::uint64_t third) noexcept;
long crucible_take_thread_pointer(std::uint64_t address) noexcept;
#if defined(__x86_64__)
std::uint64_t crucible_read_at_thread_pointer(std::uint64_t offset) noexcept;
#endif
std::uint64_t crucible_call_bare(std::uint64_t function, std::uint64_t first, std::uint64_t second,
                                 std::uint64_t third) noexcept;

// The first function in C++, with the address of the words that the kernel put on the stack.
[[noreturn]] void crucible_start_bare_program(std::uint64_t stack) noexcept;

// The symbols of a C library that no included header declares.
[[noreturn]] void __stack_chk_fail() noexcept;
int pthread_key_create(unsigned int* key, void (*destructor)(void*)) noexcept;
int pthread_setspecific(unsigned int key, void const* value) noexcept;
int __cxa_thread_atexit_impl(void (*destructor)(void*), void* object, void* library) noexcept;
int pthread_atfork(void (*prepare)(), void (*parent)(), void (*child)()) noexcept;
int fork() noexcept;

#if defined(__aarch64__)
// GCC reads the canary of this architecture from a symbol.
std::uint64_t __stack_chk_guard = 0;
#endif

}  // extern "C"

#if defined(__x86_64__)
asm(".text\n"
    ".globl _start\n"
    ".type _start, @function\n"
    "_start:\n"
    "  endbr64\n"
    "  xorl %ebp, %ebp\n"
    "  movq %rsp, %rdi\n"
    "  andq $-16, %rsp\n"
    "  call crucible_start_bare_program\n"
    "  ud2\n"
    ".size _start, . - _start\n"
    ".type crucible_issue_bare, @function\n"
    "crucible_issue_bare:\n"
    "  endbr64\n"
    "  movq %rdi, %rax\n"
    "  movq %rsi, %rdi\n"
    "  movq %rdx, %rsi\n"
    "  movq %rcx, %rdx\n"
    "  syscall\n"
    "  ret\n"
    ".size crucible_issue_bare, . - crucible_issue_bare\n"
    // arch_prctl with ARCH_SET_FS.
    ".type crucible_take_thread_pointer, @function\n"
    "crucible_take_thread_pointer:\n"
    "  endbr64\n"
    "  movq %rdi, %rsi\n"
    "  movl $0x1002, %edi\n"
    "  movl $158, %eax\n"
    "  syscall\n"
    "  ret\n"
    ".size crucible_take_thread_pointer, . - crucible_take_thread_pointer\n"
    ".type crucible_read_at_thread_pointer, @function\n"
    "crucible_read_at_thread_pointer:\n"
    "  endbr64\n"
    "  movq %fs:(%rdi), %rax\n"
    "  ret\n"
    ".size crucible_read_at_thread_pointer, . - crucible_read_at_thread_pointer\n"
    ".type crucible_call_bare, @function\n"
    "crucible_call_bare:\n"
    "  endbr64\n"
    "  movq %rdi, %rax\n"
    "  movq %rsi, %rdi\n"
    "  movq %rdx, %rsi\n"
    "  movq %rcx, %rdx\n"
    "  jmp *%rax\n"
    ".size crucible_call_bare, . - crucible_call_bare\n");
#elif defined(__aarch64__)
asm(".text\n"
    ".globl _start\n"
    ".type _start, %function\n"
    "_start:\n"
    "  mov x29, xzr\n"
    "  mov x30, xzr\n"
    "  mov x0, sp\n"
    "  bl crucible_start_bare_program\n"
    "  brk 1\n"
    ".size _start, . - _start\n"
    ".type crucible_issue_bare, %function\n"
    "crucible_issue_bare:\n"
    "  hint 34\n"
    "  mov x8, x0\n"
    "  mov x0, x1\n"
    "  mov x1, x2\n"
    "  mov x2, x3\n"
    "  svc 0\n"
    "  ret\n"
    ".size crucible_issue_bare, . - crucible_issue_bare\n"
    ".type crucible_take_thread_pointer, %function\n"
    "crucible_take_thread_pointer:\n"
    "  hint 34\n"
    "  msr tpidr_el0, x0\n"
    "  mov x0, xzr\n"
    "  ret\n"
    ".size crucible_take_thread_pointer, . - crucible_take_thread_pointer\n"
    ".type crucible_call_bare, %function\n"
    "crucible_call_bare:\n"
    "  hint 34\n"
    "  mov x16, x0\n"
    "  mov x0, x1\n"
    "  mov x1, x2\n"
    "  mov x2, x3\n"
    "  br x16\n"
    ".size crucible_call_bare, . - crucible_call_bare\n");
#endif

namespace crucible::test::bare {

namespace {

// The functions of the assembly for the code behind the region.
[[nodiscard]] long issue(long number, std::uint64_t first, std::uint64_t second, std::uint64_t third) noexcept {
    return crucible_issue_bare(number, first, second, third);
}
[[nodiscard]] long take_thread_pointer(std::uint64_t address) noexcept { return crucible_take_thread_pointer(address); }
#if defined(__x86_64__)
[[nodiscard]] std::uint64_t read_at_thread_pointer(std::uint64_t offset) noexcept {
    return crucible_read_at_thread_pointer(offset);
}
#endif
[[nodiscard]] std::uint64_t call_function(std::uint64_t function, std::uint64_t first, std::uint64_t second,
                                          std::uint64_t third) noexcept {
    return crucible_call_bare(function, first, second, third);
}

[[nodiscard]] std::uint64_t word_at(std::uint64_t address) noexcept {
    return *__builtin_bit_cast(std::uint64_t const*, address);
}
// Writes a word, and gives it back.
[[nodiscard]] std::uint64_t write_word(std::uint64_t address, std::uint64_t value) noexcept {
    return *__builtin_bit_cast(std::uint64_t*, address) = value;
}
[[nodiscard]] std::uint8_t byte_at(std::uint64_t address) noexcept {
    return *__builtin_bit_cast(std::uint8_t const*, address);
}
// A program header of the base has the layout of an Elf64_Phdr (foundation/os/Elf.h).
[[nodiscard]] ProgramHeader program_header_at(std::uint64_t address) noexcept {
    return *__builtin_bit_cast(ProgramHeader const*, address);
}
[[nodiscard]] ::foundation::core::TextView text_at(std::uint64_t address, std::size_t count) noexcept {
    return ::foundation::core::mint_foreign_text(__builtin_bit_cast(char const*, address),
                                                 ::foundation::core::ElementCount{count})
        .characters();
}
[[nodiscard]] std::uint64_t address_of_program() noexcept {
    return __builtin_bit_cast(std::uint64_t, &__ehdr_start[0]);
}
[[nodiscard]] std::uint64_t address_of_dynamic_section() noexcept {
    return __builtin_bit_cast(std::uint64_t, &_DYNAMIC[0]);
}
[[nodiscard]] std::uint64_t address_of_block() noexcept {
    return __builtin_bit_cast(std::uint64_t, __builtin_addressof(thread_block));
}
[[nodiscard]] std::uint64_t address_of_text(::foundation::core::TextView text) noexcept {
    return __builtin_bit_cast(std::uint64_t, __builtin_addressof(*text.begin()));
}

// The two lists of start functions, each from its first address to its end.
struct StartList final {
    std::uint64_t first = 0;
    std::uint64_t end = 0;
};
[[nodiscard]] StartList list_first_start_functions() noexcept {
    return StartList{.first = __builtin_bit_cast(std::uint64_t, &__preinit_array_start[0]),
                     .end = __builtin_bit_cast(std::uint64_t, &__preinit_array_end[0])};
}
[[nodiscard]] StartList list_start_functions() noexcept {
    return StartList{.first = __builtin_bit_cast(std::uint64_t, &__init_array_start[0]),
                     .end = __builtin_bit_cast(std::uint64_t, &__init_array_end[0])};
}

}  // namespace

}  // namespace crucible::test::bare

extern "C" {

namespace bare = ::crucible::test::bare;

// GCC suggests the attribute also for a function that has it (src/foundation/os/Heap.cpp).
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsuggest-attribute=returns_nonnull"
int* __errno_location() noexcept { return &bare::error_word; }
#pragma GCC diagnostic pop

int pthread_key_create(unsigned int* key, void (*destructor)(void*)) noexcept {
    return bare::take_key(*key, __builtin_bit_cast(std::uint64_t, destructor));
}

int pthread_setspecific(unsigned int /*key*/, void const* value) noexcept {
    return bare::set_value_of_key(__builtin_bit_cast(std::uint64_t, value));
}

// The base calls it only when it got no key, and the library refuses no first key.
int __cxa_thread_atexit_impl(void (*)(void*), void*, void*) noexcept { return -1; }

// No fork exists here, so no hook of a fork can run.
int pthread_atfork(void (*)(), void (*)(), void (*)()) noexcept { return 0; }

}  // extern "C"

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace crucible::test::bare {

namespace {

// The numbers of the calls of each architecture, and the type of its relative relocation (R_X86_64_RELATIVE and
// R_AARCH64_RELATIVE of <elf.h>).
#if defined(__x86_64__)
constexpr long kWrite = 1;
constexpr long kProtect = 10;
constexpr long kExitGroup = 231;
constexpr std::uint64_t kRelative = 8;
#elif defined(__aarch64__)
constexpr long kWrite = 64;
constexpr long kProtect = 226;
constexpr long kExitGroup = 94;
constexpr std::uint64_t kRelative = 1027;
#endif

[[noreturn]] void end_process(std::uint8_t code) noexcept {
    for (;;)
        static_cast<void>(issue(kExitGroup, code, 0, 0));
}

// Ends a start that cannot go on.  The report of the base needs the thread pointer, so the text goes out raw.
[[noreturn]] void refuse_start(::foundation::core::TextView text) noexcept {
    static_cast<void>(issue(kWrite, 2, address_of_text(text), text.size()));
    end_process(127);
}

constexpr std::uint64_t kWordBytes = 8;

// The tags of the dynamic section that the start reads: DT_NULL, DT_RELA, DT_RELASZ, DT_RELRSZ and DT_RELR of
// <elf.h>.
constexpr std::uint64_t kEndOfSection = 0;
constexpr std::uint64_t kRelocations = 7;
constexpr std::uint64_t kBytesOfRelocations = 8;
constexpr std::uint64_t kBytesOfPacked = 35;
constexpr std::uint64_t kPackedRelocations = 36;
// A relocation has three words: its place, its type and its value.
constexpr std::uint64_t kRelocationBytes = 3 * kWordBytes;
constexpr std::uint64_t kPlacesOfAMap = 63;

// Applies packed relocations.  An even word is the place of one word.  An odd word is a map of the 63 words behind
// the last place, one bit for each, and the next map covers the 63 words behind those.
void relocate_packed(std::uint64_t program, std::uint64_t first, std::uint64_t bytes) noexcept {
    std::uint64_t next = 0;
    for (std::uint64_t place = first; place < first + bytes; place += kWordBytes) {
        std::uint64_t const entry = word_at(place);
        if (entry % 2 == 0) {
            next = program + entry;
            static_cast<void>(write_word(next, word_at(next) + program));
            next += kWordBytes;
            continue;
        }
        for (std::uint64_t index = 0; index < kPlacesOfAMap; ++index) {
            std::uint64_t const word = next + index * kWordBytes;
            if ((entry >> (index + 1)) % 2 == 1) static_cast<void>(write_word(word, word_at(word) + program));
        }
        next += kPlacesOfAMap * kWordBytes;
    }
}

// Adds the address of the program to each word of it that holds an address.  A call through such a word, and a
// constant that holds one, is wrong before this step, so the step is a function of its own, and it reads no such word.
[[gnu::noinline]] void relocate_program() noexcept {
    std::uint64_t const program = address_of_program();
    std::uint64_t first = 0;
    std::uint64_t bytes = 0;
    std::uint64_t first_packed = 0;
    std::uint64_t bytes_of_packed = 0;
    bool has_unknown = false;
    for (std::uint64_t place = address_of_dynamic_section(); word_at(place) != kEndOfSection; place += 2 * kWordBytes) {
        std::uint64_t const value = word_at(place + kWordBytes);
        if (word_at(place) == kRelocations) first = program + value;
        if (word_at(place) == kBytesOfRelocations) bytes = value;
        if (word_at(place) == kPackedRelocations) first_packed = program + value;
        if (word_at(place) == kBytesOfPacked) bytes_of_packed = value;
    }
    for (std::uint64_t place = first; place < first + bytes; place += kRelocationBytes) {
        if (word_at(place + kWordBytes) == kRelative)
            static_cast<void>(write_word(program + word_at(place), program + word_at(place + 2 * kWordBytes)));
        else
            has_unknown = true;
    }
    relocate_packed(program, first_packed, bytes_of_packed);
    if (has_unknown) refuse_start("bare: the program has a relocation that its library does not know\n");
}

// The keys of the auxiliary vector that the start reads: AT_NULL, AT_PHDR, AT_PHNUM, AT_PAGESZ and AT_RANDOM of
// <elf.h>.
constexpr std::uint64_t kEndOfVector = 0;
constexpr std::uint64_t kProgramHeaders = 3;
constexpr std::uint64_t kCountOfHeaders = 5;
constexpr std::uint64_t kPageBytes = 6;
constexpr std::uint64_t kRandomBytes = 25;
// PT_TLS and PT_GNU_RELRO of <elf.h>.
constexpr ::foundation::os::elf::SegmentType kThreadStorage{7};
constexpr ::foundation::os::elf::SegmentType kRelocatedData{0x6474e552};
// PROT_READ of <sys/mman.h>.
constexpr std::uint64_t kReadOnly = 1;

// What the kernel puts on the stack.  Each address is zero for a fact that is not there.
struct StartFacts final {
    std::uint64_t count_of_arguments = 0;
    std::uint64_t arguments = 0;
    std::uint64_t environment = 0;
    std::uint64_t headers = 0;
    std::uint64_t count_of_headers = 0;
    std::uint64_t page_bytes = 0;
    std::uint64_t random = 0;
};

// From the address of the stack on: the count of the arguments, the arguments and a zero word, the environment and
// a zero word, and the pairs of the auxiliary vector.
[[nodiscard]] StartFacts read_start_facts(std::uint64_t stack) noexcept {
    StartFacts facts{.count_of_arguments = word_at(stack), .arguments = stack + kWordBytes};
    facts.environment = facts.arguments + (facts.count_of_arguments + 1) * kWordBytes;
    std::uint64_t place = facts.environment;
    while (word_at(place) != 0)
        place += kWordBytes;
    for (place += kWordBytes; word_at(place) != kEndOfVector; place += 2 * kWordBytes) {
        std::uint64_t const value = word_at(place + kWordBytes);
        if (word_at(place) == kProgramHeaders) facts.headers = value;
        if (word_at(place) == kCountOfHeaders) facts.count_of_headers = value;
        if (word_at(place) == kPageBytes) facts.page_bytes = value;
        if (word_at(place) == kRandomBytes) facts.random = value;
    }
    return facts;
}

// The header of a type with its address in memory, or a header of zeros for a program with none.
[[nodiscard]] ProgramHeader find_header(StartFacts const& facts, ::foundation::os::elf::SegmentType type) noexcept {
    for (std::uint64_t index = 0; index < facts.count_of_headers; ++index) {
        ProgramHeader header = program_header_at(facts.headers + index * sizeof(ProgramHeader));
        if (header.type != type) continue;
        header.address += address_of_program();
        return header;
    }
    return ProgramHeader{};
}

// Takes the write access to the pages that only the relocation writes.  The linker puts nothing else on them, and it
// ends them at a page.
void protect_relocated_data(ProgramHeader const& data, std::uint64_t page_bytes) noexcept {
    std::uint64_t const first = data.address / page_bytes * page_bytes;
    std::uint64_t const end = (data.address + data.memory_size) / page_bytes * page_bytes;
    if (end > first && issue(kProtect, first, end - first, kReadOnly) != 0)
        refuse_start("bare: the kernel refused the access of the relocated data\n");
}

[[nodiscard]] constexpr std::uint64_t round_up(std::uint64_t value, std::uint64_t unit) noexcept {
    return (value + unit - 1) / unit * unit;
}

// The places in the block of the thread: the thread storage and the thread pointer.
struct BlockPlaces final {
    std::uint64_t storage = 0;
    std::uint64_t pointer = 0;
};
[[nodiscard]] constexpr BlockPlaces places_of([[maybe_unused]] std::uint64_t bytes, std::uint64_t alignment) noexcept {
#if defined(__x86_64__)
    // The storage ends at the thread pointer, and the record begins there.
    std::uint64_t const size = round_up(bytes, alignment);
    std::uint64_t const pointer = round_up(size, kMostAlignment);
    return BlockPlaces{.storage = pointer - size, .pointer = pointer};
#elif defined(__aarch64__)
    // The thread pointer has two free words behind it, and the storage begins after them.
    return BlockPlaces{.storage = round_up(2 * kWordBytes, alignment), .pointer = 0};
#endif
}

void store_byte(std::uint64_t place, std::uint8_t value) noexcept {
    thread_block.bytes.set(::foundation::core::Index<kBlockBytes>::check(place).expect("the block has the place"),
                           value);
}

#if defined(__x86_64__)
// The words behind the thread pointer that the compiler and the base read: the thread pointer itself, the canary and
// the pointer guard.
constexpr std::uint64_t kCanaryPlace = 0x28;
constexpr std::uint64_t kPointerGuardPlace = 0x30;

void store_word(std::uint64_t place, std::uint64_t value) noexcept {
    for (std::uint64_t byte = 0; byte < kWordBytes; ++byte)
        store_byte(place + byte, ::foundation::core::wrapping_narrow<std::uint8_t>(value >> (8 * byte)));
}
#endif

// Builds the thread storage of the program and its record, and sets the thread pointer.  Half of the block is more
// than the record and the alignments need.
void set_thread_pointer(ProgramHeader const& storage, RandomWords const& words) noexcept {
    std::uint64_t const alignment = storage.alignment == 0 ? 1 : storage.alignment;
    if (alignment > kMostAlignment || storage.memory_size > kBlockBytes / 2)
        refuse_start("bare: the thread storage of the program does not fit into its block\n");
    if (storage.address % alignment != 0)
        refuse_start("bare: the image of the thread storage has not its own alignment\n");
    storage_of_start = ThreadStorage{.image = storage.address,
                                     .file_bytes = storage.file_size,
                                     .bytes = storage.memory_size,
                                     .alignment = alignment};
    BlockPlaces const places = places_of(storage.memory_size, alignment);
    for (std::uint64_t byte = 0; byte < storage.file_size; ++byte)
        store_byte(places.storage + byte, byte_at(storage.address + byte));
    std::uint64_t const address = address_of_block() + places.pointer;
#if defined(__x86_64__)
    store_word(places.pointer, address);
    store_word(places.pointer + kCanaryPlace, words.canary);
    store_word(places.pointer + kPointerGuardPlace, words.pointer_guard);
#elif defined(__aarch64__)
    __stack_chk_guard = words.canary;
    pointer_guard_word = words.pointer_guard;
#endif
    if (take_thread_pointer(address) != 0) refuse_start("bare: the kernel refused the thread pointer\n");
}

// Each step before the thread pointer has its value.
[[nodiscard, gnu::flatten, gnu::noinline]] StartFacts prepare_thread(std::uint64_t stack) noexcept {
    StartFacts const facts = read_start_facts(stack);
    first_argument = facts.arguments;
    count_of_arguments = facts.count_of_arguments;
    if (facts.headers == 0 || facts.page_bytes == 0 || facts.random == 0)
        refuse_start("bare: the kernel gave no program headers, no page size or no random bytes\n");
    protect_relocated_data(find_header(facts, kRelocatedData), facts.page_bytes);
    // The low byte of the canary is zero, so a text that runs past its end cannot write it.
    random_of_kernel = RandomWords{.canary = word_at(facts.random) & ~std::uint64_t{0xFF},
                                   .pointer_guard = word_at(facts.random + kWordBytes)};
    set_thread_pointer(find_header(facts, kThreadStorage), random_of_kernel);
    return facts;
}

// Calls each function of a list with the arguments of main.
void run_start_functions(StartList const& list, StartFacts const& facts) noexcept {
    for (std::uint64_t place = list.first; place != list.end; place += kWordBytes)
        static_cast<void>(call_function(word_at(place), facts.count_of_arguments, facts.arguments, facts.environment));
}

int take_key(unsigned int& key, std::uint64_t destructor) noexcept {
    if (destructor_of_key != 0) return static_cast<int>(::foundation::os::Errno::eagain);
    destructor_of_key = destructor;
    key = 0;
    return 0;
}

int set_value_of_key(std::uint64_t value) noexcept {
    value_of_key = value;
    return 0;
}

}  // namespace

::foundation::core::Option<::foundation::core::TextView> argument_at(std::size_t position) noexcept {
    if (position >= count_of_arguments) return ::foundation::core::none;
    std::uint64_t const first = word_at(first_argument + position * kWordBytes);
    std::size_t count = 0;
    while (byte_at(first + count) != 0)
        ++count;
    return ::foundation::core::some(text_at(first, count));
}

RandomWords read_guard_words() noexcept {
#if defined(__x86_64__)
    return RandomWords{.canary = read_at_thread_pointer(kCanaryPlace),
                       .pointer_guard = read_at_thread_pointer(kPointerGuardPlace)};
#elif defined(__aarch64__)
    return RandomWords{.canary = __stack_chk_guard, .pointer_guard = pointer_guard_word};
#endif
}

RandomWords read_random_words() noexcept { return random_of_kernel; }

ThreadStorage storage_of_program() noexcept { return storage_of_start; }

// A destructor can give the key a value again, and a C library goes through the keys four times for that.
void end_thread_of_library() noexcept {
    for (std::uint32_t round = 0; round < ::foundation::os::kThreadExitRounds && value_of_key != 0; ++round) {
        std::uint64_t const value = value_of_key;
        value_of_key = 0;
        static_cast<void>(call_function(destructor_of_key, value, 0, 0));
    }
}

}  // namespace crucible::test::bare

// The steps of the start of test/bare/BareLibrary.h.
void crucible_start_bare_program(std::uint64_t stack) noexcept {
    bare::relocate_program();
    bare::StartFacts const facts = bare::prepare_thread(stack);
    bare::run_start_functions(bare::list_first_start_functions(), facts);
    bare::run_start_functions(bare::list_start_functions(), facts);
    bare::end_process(bare::run_bare_program());
}

void __stack_chk_fail() noexcept {
    ::foundation::core::fatal("a function wrote past the end of an object in its frame");
}

int fork() noexcept {
    bare::error_word = static_cast<int>(::foundation::os::Errno::enosys);
    return -1;
}
