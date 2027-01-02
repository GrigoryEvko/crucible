#pragma once

// A model of a disk that keeps only what a sync covered, under a store of a test.
//
//   SyncedDisk& disk = SyncedDisk::of_process();
//   disk.watch(root, seed)       reads the tree at root as the disk, and traps each later call of the
//                                thread that changes a file.  False when the host refuses a filter.
//   disk.start(faults)           from here on, each trapped call changes the model, and each fault hits
//                                its call.
//   disk.stop()                  from here on, a trapped call reaches the kernel alone
//   disk.promised                the count of the commits that the store answered.  Each state keeps it.
//   disk.keep_states()           keeps the states that a loss of the power can leave now
//   disk.look_at_states(scratch, name, look)
//                                makes the tree of each kept state at name under scratch, one after the other
//                                (test/state_tree.h), and calls look(tree, promised), which gives the reason that the
//                                state is wrong or no text
//
// Two views
//   The model has two views of each file and of each directory: what the calls wrote, and what a sync that
//   passed put on the disk.  A sync that fails loses each change that no earlier sync covered.  A later
//   sync passes, and it does not put them on the disk.  So does Linux: it tells the error of a writeback
//   one time, and the pages look healthy after it.
//
// States
//   The model keeps states after each trapped call, because the power can go there:
//     least    only what is on the disk
//     log      the same, with each byte and the entry of the log
//     root     the same, with each entry of the root
//     random   a random part of the changes that no sync covers, in sectors for a file.  A file can also
//              end at a page inside a write.
//     whole    each change, as after the end of the process alone
//
// Faults
//   A fault gives its call an error, and the kernel does not get the call.  The requests of a ring come from
//   its queues.  The kernel does each one, and the model changes its end before the store reads it.
//
// The filter stays until the end of the thread, so a test watches in a child process.  The handler runs each
// trapped call itself, with a mark in the sixth argument that the filter lets through.

#include "filtered_call.h"
#include "foundation/philox_stream.h"
#include "state_tree.h"

#include <fixy/Core.h>
#include <foundation/Quarantine.h>
#include <foundation/os/Errno.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[disk-of-synced-bytes]: a handler of trapped calls keeps what each sync put on the disk, and it reads the queues of a ring of the kernel, which no door of the base gives")
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <functional>
#include <linux/filter.h>
#include <linux/io_uring.h>
#include <linux/seccomp.h>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace crucible::test {

// The call of a store that a fault hits.  A request of a ring has no call of its own.
enum class FaultSite : std::uint8_t {
    fsync,
    fdatasync,
    openat2,
    mkdirat,
    linkat,
    renameat,
    write,
    enter_ring,
    ring_write,
    ring_sync,
};

// One fault of a run (the faults).
struct DiskFault {
    FaultSite site = FaultSite::fsync;
    // The number of the call since the start, from one on.  For a request of a ring, the place in its
    // submission, counted around.
    std::uint32_t nth = 1;
    ::foundation::os::Errno error = ::foundation::os::Errno::eio;
    // True for a short transfer in place of the error, as on a disk that gets full.  The kernel takes whole
    // pages, so a call ends at the first page after its start, and a call with no such page gets enospc.  A
    // request of a ring moves half of its bytes, because the store writes the whole file again.
    bool is_short = false;
    // True for a fault of each call of the site.
    bool hits_each = false;
};
using DiskFaults = ::fixy::FixedList<DiskFault, 2>;

// What a look at the kept states found.
struct StatesLooked {
    std::size_t states = 0;
    std::size_t wrong = 0;
};

// The std string of a text.
[[nodiscard]] inline std::string string_of(::fixy::TextView text) {
    std::string copy{};
    for (char const letter : text)
        copy.push_back(letter);
    return copy;
}

[[noreturn]] inline void end_model(char const* reason) {
    std::printf("the model of the disk stops: %s (errno %d)\n", reason, errno);
    std::fflush(stdout);
    ::_exit(7);
}

class SyncedDisk final {
public:
    [[nodiscard]] static SyncedDisk& of_process() {
        static SyncedDisk disk{};
        return disk;
    }

    // The commits that the store answered until now, for the states from here on.
    std::size_t promised = 0;

    [[nodiscard]] bool watch(::fixy::TextView root, std::uint64_t seed) {
        random_ = PhiloxStream{seed};
        root_ = read_tree_(string_of(root));
        return trap_calls_();
    }

    void start(DiskFaults const& faults) {
        faults_.clear();
        for (DiskFault const& fault : faults)
            faults_.push_back(fault);
        hits_ = 0;
        least_free_ = kMostCounted + 1;
        calls_of_.clear();
        is_on_ = true;
    }

    void stop() { is_on_ = false; }

    // The count of the faults that hit a call since the start.
    [[nodiscard]] std::size_t hits() const { return hits_; }

    // The fewest descriptors that the process could still open at a submission to the ring since the start, or
    // no value for a run with no submission.  The count opens each of them, so only a process with a low limit
    // of open files gets it: a limit above kMostCounted gives kMostCounted.
    [[nodiscard]] ::fixy::Option<std::size_t> least_free_descriptors() const {
        if (least_free_ > kMostCounted) return ::fixy::none;
        return ::fixy::some(std::size_t{least_free_});
    }

    void keep_states() {
        for (Part const part : {Part::least, Part::log, Part::root, Part::random, Part::random, Part::whole})
            keep_(part);
    }

    // Reports the first wrong state of the look, and drops the states.
    template <class Look>
    [[nodiscard]] StatesLooked look_at_states(::fixy::fs::TemporaryDirectory const& scratch, ::fixy::CText name,
                                              Look const& look) {
        StatesLooked looked{};
        // The tree borrows the texts of a state until the next one, so it ends before the states.
        std::vector<State> const states = std::exchange(states_, {});
        StateTree tree{scratch, name};
        for (State const& state : states) {
            tree.turn_to(entries_of_(state));
            ::fixy::TextView const reason = look(tree, state.promised);
            ++looked.states;
            if (reason.size() == 0) continue;
            if (looked.wrong++ == 0) {
                ::fixy::report(::fixy::Sink::Err, "the state {} after the call {} with {} answered commits: {}\n",
                               name_of_(state.part), state.call, state.promised, reason);
            }
        }
        tree.remove();
        return looked;
    }

private:
    using NodeId = std::uint64_t;
    using Names = std::map<std::string, NodeId>;

    // The part of the changes that a state has (the states).
    enum class Part : std::uint8_t {
        least,
        log,
        root,
        random,
        whole
    };

    [[nodiscard]] static ::fixy::TextView name_of_(Part part) {
        switch (part) {
            case Part::least:
                return ::fixy::TextView{"least"};
            case Part::log:
                return ::fixy::TextView{"log"};
            case Part::root:
                return ::fixy::TextView{"root"};
            case Part::random:
                return ::fixy::TextView{"random"};
            case Part::whole:
                return ::fixy::TextView{"whole"};
            default:
                end_model("a state has a part");
        }
    }

    // A state of the disk: the bytes of each file by its path, and a path with a slash at its end and no bytes
    // for a directory.
    struct State {
        std::map<std::string, std::shared_ptr<std::string const>> files{};
        std::size_t promised = 0;
        std::uint64_t call = 0;
        Part part = Part::least;
    };

    // One change of a file or of a directory that no sync covers yet.
    struct Change {
        enum class Kind : std::uint8_t {
            write,
            cut,
            add,
            remove,
            move
        } kind = Kind::write;
        std::size_t offset = 0;
        std::string bytes{};
        std::string name{};
        std::string target{};
        NodeId node = 0;
    };

    // A file or a directory: what is on the disk, and the changes after it.
    struct Node {
        bool is_directory = false;
        std::string disk{};
        Names disk_names{};
        std::vector<Change> changes{};
    };

    // A request that the kernel has.
    struct Request {
        bool is_sync = false;
        bool has_fault = false;
        DiskFault fault{};
        NodeId node = 0;
        std::string bytes{};
        std::size_t offset = 0;
        bool is_synced = false;
    };

    struct Arguments {
        std::uint64_t first = 0;
        std::uint64_t second = 0;
        std::uint64_t third = 0;
        std::uint64_t fourth = 0;
        std::uint64_t fifth = 0;
    };

    // The mark of a call of the handler, which the filter lets through.
    static constexpr std::uint32_t kMark = 0x5AB1E0FFU;
    static constexpr std::size_t kSector = 512;
    static constexpr std::size_t kPage = 4096;

    template <class Target>
    [[nodiscard]] static Target at_address_(std::uint64_t address) {
        return reinterpret_cast<Target>(address);
    }

    // Runs a call past the filter.  A negative value is an errno.
    [[nodiscard]] static long run_(long number, Arguments const& words) {
        long const answer = issue_past_filter(number, words.first, words.second, words.third, words.fourth, words.fifth,
                                              std::uint64_t{kMark});
        return answer < 0 ? -errno : answer;
    }

    [[nodiscard]] std::uint32_t draw_(std::uint32_t bound) { return random_.next_word() % bound; }

    // --- the tree ---

    // The kernel gives the inode of an ended file to a later one, so each node has a number of its own.
    NodeId make_node_(std::uint64_t inode, bool is_directory) {
        NodeId const node = ++last_node_;
        nodes_[node].is_directory = is_directory;
        node_of_[inode] = node;
        return node;
    }

    // The node of a descriptor, or zero for a file that the model does not have.
    [[nodiscard]] NodeId node_at_(std::uint64_t descriptor) {
        struct stat status{};
        if (::fstat(::fixy::wrapping_narrow<int>(descriptor), &status) != 0) return 0;
        auto const found = node_of_.find(status.st_ino);
        return found == node_of_.end() ? 0 : found->second;
    }

    [[nodiscard]] static std::uint64_t inode_of_(std::uint64_t directory, char const* name) {
        struct stat status{};
        return ::fstatat(::fixy::wrapping_narrow<int>(directory), name, &status, AT_SYMLINK_NOFOLLOW) == 0
                 ? status.st_ino
                 : 0;
    }

    static void change_(Change const& change, std::string& bytes) {
        if (change.kind == Change::Kind::cut) {
            bytes.resize(change.offset);
            return;
        }
        bytes.resize(std::max(bytes.size(), change.offset + change.bytes.size()));
        bytes.replace(change.offset, change.bytes.size(), change.bytes);
    }

    static void change_(Change const& change, Names& names) {
        if (change.kind == Change::Kind::add) names[change.name] = change.node;
        if (change.kind == Change::Kind::remove) names.erase(change.name);
        if (change.kind == Change::Kind::move) {
            names.erase(change.name);
            names[change.target] = change.node;
        }
    }

    // A sync of a node: one that passed puts its changes on the disk, and one that failed loses them.
    void sync_(NodeId id, bool has_passed) {
        if (id == 0) return;
        Node& node = nodes_[id];
        for (Change const& change : node.changes) {
            if (!has_passed) break;
            if (node.is_directory) {
                change_(change, node.disk_names);
            } else {
                change_(change, node.disk);
            }
        }
        node.changes.clear();
        has_changed_ = true;
    }

    // A change of a file or of a directory that no sync covers yet.
    void add_change_(NodeId id, Change change) {
        nodes_[id].changes.push_back(std::move(change));
        has_changed_ = true;
    }

    [[nodiscard]] NodeId read_tree_(std::string const& path) {
        struct stat status{};
        if (::lstat(path.c_str(), &status) != 0) end_model("a file of the store has no status");
        NodeId const node = make_node_(status.st_ino, S_ISDIR(status.st_mode));
        if (!S_ISDIR(status.st_mode)) {
            std::string bytes(::fixy::saturating_narrow<std::size_t>(status.st_size), '\0');
            std::FILE* const file = std::fopen(path.c_str(), "rb");
            if (file == nullptr || std::fread(bytes.data(), 1, bytes.size(), file) != bytes.size())
                end_model("a file of the store does not read");
            std::fclose(file);
            nodes_[node].disk = bytes;
            return node;
        }
        for (std::string const& name : names_at_(path)) {
            NodeId const child = read_tree_(path + "/" + name);
            nodes_[node].disk_names[name] = child;
        }
        return node;
    }

    // --- the states ---

    // The bytes of a file with a random part of its changes, in sectors.
    [[nodiscard]] std::string random_bytes_(Node const& node) {
        std::string bytes = node.disk;
        for (Change const& change : node.changes) {
            if (change.kind == Change::Kind::cut) {
                if (draw_(2) == 0) change_(change, bytes);
                continue;
            }
            std::size_t const end = change.offset + change.bytes.size();
            std::size_t const page = (bytes.size() / kPage + 1) * kPage;
            std::uint32_t const pick = draw_(8);
            if (pick == 0) continue;
            std::size_t const size = pick == 1 && page < end ? page : std::max(end, bytes.size());
            bytes.resize(size);
            for (std::size_t sector = change.offset / kSector; sector * kSector < end; ++sector) {
                if (draw_(4) == 0) continue;
                std::size_t const first = std::max(sector * kSector, change.offset);
                std::size_t const last = std::min({(sector + 1) * kSector, end, size});
                for (std::size_t place = first; place < last; ++place)
                    bytes[place] = change.bytes[place - change.offset];
            }
        }
        return bytes;
    }

    [[nodiscard]] bool has_change_(Part part, NodeId node, Change const& change) {
        if (part == Part::whole || (part == Part::root && node == root_)) return true;
        if (part == Part::log) return change.kind == Change::Kind::add && change.name == "log";
        return part == Part::random && draw_(2) == 0;
    }

    void flatten_(NodeId id, std::string const& path, Part part, State& state) {
        Node const& node = nodes_[id];
        if (node.is_directory) {
            Names names = node.disk_names;
            for (Change const& change : node.changes)
                if (has_change_(part, id, change)) change_(change, names);
            if (!path.empty()) state.files[path + "/"] = nullptr;
            for (auto const& [name, child] : names)
                flatten_(child, path.empty() ? name : path + "/" + name, part, state);
            return;
        }
        if (node.changes.empty()) {
            // The states share the bytes of a file that does not change.
            std::shared_ptr<std::string const>& shared = shared_[id];
            if (shared == nullptr || *shared != node.disk) shared = std::make_shared<std::string const>(node.disk);
            state.files[path] = shared;
            return;
        }
        std::string bytes = node.disk;
        if (part == Part::random) bytes = random_bytes_(node);
        if (part == Part::whole || (part == Part::log && path == "log"))
            for (Change const& change : node.changes)
                change_(change, bytes);
        state.files[path] = std::make_shared<std::string const>(std::move(bytes));
    }

    void keep_(Part part) {
        State state{.promised = promised, .call = calls_, .part = part};
        flatten_(root_, "", part, state);
        std::hash<std::string> const hash_of{};
        std::size_t mark = promised;
        for (auto const& [path, bytes] : state.files) {
            mark = mark * 1099511628211ULL + hash_of(path);
            if (bytes != nullptr) mark = mark * 1099511628211ULL + hash_of(*bytes);
        }
        if (seen_.insert(mark).second) states_.push_back(std::move(state));
    }

    // --- the faults ---

    // The errno of the fault of the next call of a site, or zero.  A short transfer gives minus one.
    [[nodiscard]] int fault_of_(FaultSite site) {
        std::uint32_t const nth = ++calls_of_[site];
        for (DiskFault const& fault : faults_) {
            if (fault.site != site || (fault.nth != nth && !fault.hits_each)) continue;
            ++hits_;
            return fault.is_short ? -1 : static_cast<int>(fault.error);
        }
        return 0;
    }

    // --- the calls ---

    void add_name_(std::uint64_t directory, char const* name, NodeId node) {
        add_change_(node_at_(directory), Change{.kind = Change::Kind::add, .name = name, .node = node});
    }

    [[nodiscard]] long sync_file_(long number, FaultSite site, Arguments const& words) {
        NodeId const node = node_at_(words.first);
        int const fault = fault_of_(site);
        if (fault != 0) {
            sync_(node, false);
            return -fault;
        }
        long const answer = run_(number, words);
        if (answer == 0) sync_(node, true);
        return answer;
    }

    [[nodiscard]] long open_file_(Arguments const& words) {
        char const* const name = at_address_<char const*>(words.second);
        std::uint64_t const flags = at_address_<::open_how const*>(words.third)->flags;
        bool const has_no_name = (flags & O_TMPFILE) == O_TMPFILE;
        bool const was_there = !has_no_name && inode_of_(words.first, name) != 0;
        if (int const fault = fault_of_(FaultSite::openat2); fault != 0) return -fault;
        long const answer = run_(SYS_openat2, words);
        if (answer < 0 || (!has_no_name && ((flags & O_CREAT) == 0 || was_there))) return answer;
        struct stat status{};
        if (::fstat(::fixy::wrapping_narrow<int>(answer), &status) != 0) end_model("a new file has no status");
        NodeId const node = make_node_(status.st_ino, false);
        if (!has_no_name) add_name_(words.first, name, node);
        return answer;
    }

    [[nodiscard]] long make_directory_(Arguments const& words) {
        char const* const name = at_address_<char const*>(words.second);
        if (int const fault = fault_of_(FaultSite::mkdirat); fault != 0) return -fault;
        long const answer = run_(SYS_mkdirat, words);
        if (answer == 0) add_name_(words.first, name, make_node_(inode_of_(words.first, name), true));
        return answer;
    }

    [[nodiscard]] long link_file_(Arguments const& words) {
        if (int const fault = fault_of_(FaultSite::linkat); fault != 0) return -fault;
        long const answer = run_(SYS_linkat, words);
        if (answer == 0) {
            char const* const from = at_address_<char const*>(words.second);
            NodeId const node = *from == '\0' ? node_at_(words.first) : node_of_[inode_of_(words.first, from)];
            add_name_(words.third, at_address_<char const*>(words.fourth), node);
        }
        return answer;
    }

    [[nodiscard]] long rename_file_(long number, Arguments const& words) {
        char const* const from = at_address_<char const*>(words.second);
        NodeId const node = node_of_[inode_of_(words.first, from)];
        if (int const fault = fault_of_(FaultSite::renameat); fault != 0) return -fault;
        long const answer = run_(number, words);
        if (answer == 0) {
            add_change_(node_at_(words.first), Change{.kind = Change::Kind::move,
                                                      .name = from,
                                                      .target = at_address_<char const*>(words.fourth),
                                                      .node = node});
        }
        return answer;
    }

    [[nodiscard]] long remove_file_(Arguments const& words) {
        long const answer = run_(SYS_unlinkat, words);
        if (answer == 0) {
            add_change_(node_at_(words.first),
                        Change{.kind = Change::Kind::remove, .name = at_address_<char const*>(words.second)});
        }
        return answer;
    }

    [[nodiscard]] long write_file_(Arguments words) {
        NodeId const node = node_at_(words.first);
        if (node == 0) return run_(SYS_write, words);
        int const descriptor = ::fixy::wrapping_narrow<int>(words.first);
        struct stat status{};
        if (::fstat(descriptor, &status) != 0) end_model("a file of the store has no status");
        bool const is_append = (::fcntl(descriptor, F_GETFL) & O_APPEND) != 0;
        std::size_t const offset =
            ::fixy::saturating_narrow<std::size_t>(is_append ? status.st_size : ::lseek(descriptor, 0, SEEK_CUR));
        int const fault = fault_of_(FaultSite::write);
        if (fault > 0) return -fault;
        if (fault < 0) {
            std::size_t const page = (offset / kPage + 1) * kPage;
            if (page >= offset + words.third) return -ENOSPC;
            words.third = page - offset;
        }
        long const answer = run_(SYS_write, words);
        if (answer > 0) {
            add_change_(node, Change{.offset = offset,
                                     .bytes = std::string(at_address_<char const*>(words.second),
                                                          ::fixy::saturating_narrow<std::size_t>(answer))});
        }
        return answer;
    }

    [[nodiscard]] long cut_file_(Arguments const& words) {
        long const answer = run_(SYS_ftruncate, words);
        if (answer == 0)
            add_change_(node_at_(words.first),
                        Change{.kind = Change::Kind::cut, .offset = static_cast<std::size_t>(words.second)});
        return answer;
    }

    // --- the ring ---

    [[nodiscard]] long set_up_ring_(Arguments const& words) {
        long const answer = run_(SYS_io_uring_setup, words);
        if (answer >= 0) {
            ring_ = *at_address_<::io_uring_params const*>(words.second);
            queues_ = nullptr;
            entries_ = nullptr;
            ends_taken_ = 0;
            requests_.clear();
        }
        return answer;
    }

    // Finds the two maps of the ring, which the store makes after the setup.
    void find_ring_() {
        std::FILE* const maps = std::fopen("/proc/self/maps", "r");
        if (maps == nullptr) end_model("the maps of the process do not read");
        char line[512]{};
        while (std::fgets(line, sizeof line, maps) != nullptr) {
            if (!std::string{line}.contains("io_uring")) continue;
            unsigned long first = 0;
            unsigned long end = 0;
            unsigned long offset = 0;
            char rights[8]{};
            if (std::sscanf(line, "%lx-%lx %7s %lx", &first, &end, rights, &offset) != 4) continue;
            if (offset == IORING_OFF_SQ_RING) queues_ = at_address_<std::byte*>(first);
            if (offset == IORING_OFF_SQES) entries_ = at_address_<::io_uring_sqe*>(first);
        }
        std::fclose(maps);
        if (queues_ == nullptr || entries_ == nullptr) end_model("the ring has no maps");
    }

    [[nodiscard]] std::uint32_t& word_of_ring_(std::uint32_t offset) const {
        return *reinterpret_cast<std::uint32_t*>(queues_ + offset);
    }

    // The queued requests of a submission, in order, each with its fault.
    [[nodiscard]] std::vector<std::pair<std::uint64_t, Request>> read_queue_(std::uint32_t queued) {
        std::uint32_t const mask = ring_.sq_entries - 1;
        std::uint32_t const tail = word_of_ring_(ring_.sq_off.tail);
        std::vector<std::pair<std::uint64_t, Request>> asked{};
        for (std::uint32_t back = queued; back != 0; --back) {
            std::uint32_t const place = word_of_ring_(
                ring_.sq_off.array + static_cast<std::uint32_t>(sizeof(std::uint32_t)) * ((tail - back) & mask));
            ::io_uring_sqe const& entry = entries_[place];
            Request request{.is_sync = entry.opcode == IORING_OP_FSYNC,
                            .node = node_at_(::fixy::wrapping_narrow<std::uint64_t>(entry.fd))};
            if (entry.opcode == IORING_OP_WRITE) {
                request.bytes.assign(at_address_<char const*>(entry.addr), entry.len);
                request.offset = entry.off;
                request.is_synced = (::fixy::wrapping_narrow<std::uint32_t>(entry.rw_flags) & RWF_DSYNC) != 0;
            }
            FaultSite const site = request.is_sync ? FaultSite::ring_sync : FaultSite::ring_write;
            for (DiskFault const& fault : faults_) {
                if (fault.site != site || (!fault.hits_each && fault.nth % queued != asked.size())) continue;
                request.has_fault = true;
                request.fault = fault;
            }
            asked.emplace_back(entry.user_data, std::move(request));
        }
        return asked;
    }

    // Gives the end of a request its fault, and does its work in the model.
    void end_request_(Request const& request, ::io_uring_cqe& end) {
        if (request.has_fault) {
            ++hits_;
            end.res = request.fault.is_short ? ::fixy::saturating_narrow<int>(request.bytes.size() / 2)
                                             : -static_cast<int>(request.fault.error);
        }
        if (request.is_sync) {
            // The kernel cancels a request that no worker takes, so it wrote nothing.
            if (end.res != -ECANCELED) sync_(request.node, end.res == 0);
            return;
        }
        if (end.res <= 0) return;
        std::size_t const count = ::fixy::saturating_narrow<std::size_t>(end.res);
        add_change_(request.node, Change{.offset = request.offset, .bytes = request.bytes.substr(0, count)});
        if (request.is_synced && count == request.bytes.size()) sync_(request.node, true);
    }

    // The count of the descriptors that the process can still open, at most kMostCounted of them.
    [[nodiscard]] static std::size_t count_free_descriptors_(std::uint64_t descriptor) {
        std::vector<int> copies{};
        while (copies.size() < kMostCounted) {
            int const copy = ::fcntl(::fixy::wrapping_narrow<int>(descriptor), F_DUPFD_CLOEXEC, 0);
            if (copy < 0) break;
            copies.push_back(copy);
        }
        for (int const copy : copies)
            ::close(copy);
        return copies.size();
    }

    // The ends of one wait stand in the completion queue together, and the failed syncs come first: the
    // writeback of a directory is one for each of its syncs, and one of them tells its error.
    [[nodiscard]] long enter_ring_(Arguments const& words) {
        if (queues_ == nullptr) find_ring_();
        least_free_ = std::min(least_free_, count_free_descriptors_(words.first));
        std::vector<std::pair<std::uint64_t, Request>> asked =
            read_queue_(::fixy::wrapping_narrow<std::uint32_t>(words.second));
        if (int const fault = fault_of_(FaultSite::enter_ring); fault != 0) return -fault;
        long const answer = run_(SYS_io_uring_enter, words);
        // An error of the call is negative, and it takes no request.
        std::size_t taken = ::fixy::saturating_narrow<std::size_t>(answer);
        for (auto& [mark, request] : asked) {
            if (taken == 0) break;
            requests_[mark] = std::move(request);
            --taken;
        }
        std::uint32_t const tail = __atomic_load_n(&word_of_ring_(ring_.cq_off.tail), __ATOMIC_ACQUIRE);
        ::io_uring_cqe* const ends = reinterpret_cast<::io_uring_cqe*>(queues_ + ring_.cq_off.cqes);
        std::uint32_t left = tail - ends_taken_;
        for (bool const has_fault : {true, false}) {
            for (std::uint32_t place = ends_taken_; place != tail; ++place) {
                ::io_uring_cqe& end = ends[place & (ring_.cq_entries - 1)];
                auto const found = requests_.find(end.user_data);
                if (found == requests_.end() || found->second.has_fault != has_fault) continue;
                Request const request = found->second;
                requests_.erase(found);
                end_request_(request, end);
                --left;
            }
        }
        if (left != 0) end_model("an end has no request");
        ends_taken_ = tail;
        return answer;
    }

    // --- the trap ---

    [[nodiscard]] long do_call_(long number, Arguments const& words) {
        // A ring outlives a start, so the model takes its setup in each case.
        if (number == SYS_io_uring_setup) return set_up_ring_(words);
        if (!is_on_) return run_(number, words);
        switch (number) {
            case SYS_fsync:
                return sync_file_(number, FaultSite::fsync, words);
            case SYS_fdatasync:
                return sync_file_(number, FaultSite::fdatasync, words);
            case SYS_openat2:
                return open_file_(words);
            case SYS_mkdirat:
                return make_directory_(words);
            case SYS_linkat:
                return link_file_(words);
            case SYS_renameat:
            case SYS_renameat2:
                return rename_file_(number, words);
            case SYS_unlinkat:
                return remove_file_(words);
            case SYS_write:
                return write_file_(words);
            case SYS_ftruncate:
                return cut_file_(words);
            case SYS_io_uring_enter:
                return enter_ring_(words);
            default:
                end_model("the filter trapped a call that the model does not have");
        }
    }

    static constexpr long kTrapped[] = {SYS_fsync,  SYS_fdatasync, SYS_openat2,        SYS_mkdirat,
                                        SYS_linkat, SYS_renameat,  SYS_renameat2,      SYS_unlinkat,
                                        SYS_write,  SYS_ftruncate, SYS_io_uring_setup, SYS_io_uring_enter};

    static void answer_(std::uint64_t record) noexcept {
        int const before = errno;
        // The kernel gives the registers back as they were before the call, so the number is in its register.
#if defined(__x86_64__)
        std::uint64_t const number = word_at(record + place_of_register(REG_RAX));
#else
        std::uint64_t const number = word_at(record + place_of_register(8));
#endif
        Arguments const words{.first = word_at(record + place_of_argument(CallArgument::first)),
                              .second = word_at(record + place_of_argument(CallArgument::second)),
                              .third = word_at(record + place_of_argument(CallArgument::third)),
                              .fourth = word_at(record + place_of_argument(CallArgument::fourth)),
                              .fifth = word_at(record + place_of_argument(CallArgument::fifth))};
        SyncedDisk& disk = of_process();
        long const answer = disk.do_call_(::fixy::wrapping_narrow<long>(number), words);
        if (disk.is_on_) {
            ++disk.calls_;
            // A call that changes nothing, such as an open, leaves the states of the call before it.
            if (std::exchange(disk.has_changed_, false)) disk.keep_states();
        }
        word_at(record + kCallResult) = ::fixy::wrapping_narrow<std::uint64_t>(answer);
        errno = before;
    }

    [[nodiscard]] static bool trap_calls_() {
        constexpr std::uint32_t kSixthArgument = offsetof(::seccomp_data, args) + 5 * sizeof(std::uint64_t);
        std::vector<::sock_filter> filter{BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(::seccomp_data, nr))};
        std::size_t left = std::size(kTrapped);
        for (long const number : kTrapped) {
            filter.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ::fixy::wrapping_narrow<std::uint32_t>(number),
                                      ::fixy::wrapping_narrow<std::uint8_t>(left), 0));
            --left;
        }
        filter.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
        filter.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, kSixthArgument));
        filter.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, kMark, 0, 1));
        filter.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
        filter.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_TRAP));
        return answer_trapped_calls<answer_>()
            && install_filter(::sock_fprog{.len = ::fixy::wrapping_narrow<unsigned short>(filter.size()),
                                           .filter = filter.data()});
    }

    // --- the entries of a directory and of a state ---

    // The names in the directory at path.
    [[nodiscard]] static std::vector<std::string> names_at_(std::string const& path) {
        std::vector<std::string> names{};
        ::DIR* const level = ::opendir(path.c_str());
        if (level == nullptr) end_model("a directory does not open");
        while (::dirent const* const entry = ::readdir(level)) {
            names.emplace_back(entry->d_name);
            if (names.back() == "." || names.back() == "..") names.pop_back();
        }
        ::closedir(level);
        return names;
    }

    // The entries of a state, which borrow its names and its bytes.  The map has them in the byte order of their names.
    [[nodiscard]] static StateEntries entries_of_(State const& state CRUCIBLE_LIFETIMEBOUND) {
        auto file = state.files.begin();
        return ::fixy::mint_heap_array_with<StateEntry>(
            ::foundation::effects::testing::test().alloc,
            ::fixy::HeapCount<StateEntry>::check(state.files.size()).expect("a state has few files"),
            [&file](std::size_t /*place*/) noexcept {
                auto const& [name, bytes] = *file;
                ++file;
                return StateEntry{.name = text_of_(name),
                                  .bytes = bytes == nullptr ? ::fixy::TextView{} : text_of_(*bytes)};
            });
    }
    static void entries_of_(State const&& state) = delete("the entries borrow the state");

    [[nodiscard]] static ::fixy::TextView text_of_(std::string const& text CRUCIBLE_LIFETIMEBOUND) {
        return ::fixy::mint_foreign_text(text.data(), ::fixy::ElementCount{text.size()}).characters();
    }
    static void text_of_(std::string const&& text) = delete("the text borrows the string");

    PhiloxStream random_{0};
    std::map<NodeId, Node> nodes_{};
    std::map<std::uint64_t, NodeId> node_of_{};
    std::map<NodeId, std::shared_ptr<std::string const>> shared_{};
    NodeId last_node_ = 0;
    NodeId root_ = 0;
    bool is_on_ = false;
    bool has_changed_ = false;
    std::uint64_t calls_ = 0;

    std::vector<DiskFault> faults_{};
    std::map<FaultSite, std::uint32_t> calls_of_{};
    std::size_t hits_ = 0;
    static constexpr std::size_t kMostCounted = 128;
    std::size_t least_free_ = kMostCounted + 1;

    std::vector<State> states_{};
    std::set<std::size_t> seen_{};

    ::io_uring_params ring_{};
    std::byte* queues_ = nullptr;
    ::io_uring_sqe* entries_ = nullptr;
    std::uint32_t ends_taken_ = 0;
    std::map<std::uint64_t, Request> requests_{};
};

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
