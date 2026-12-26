#include "kept_pack.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <thread>
#include <utility>

namespace kept {
namespace {

constexpr char Magic[8] = {'r', 'e', 'C', 'K', '2', 'P', 'K', '1'};

std::uint64_t step(std::uint64_t hash, std::uint64_t word) {
    hash = (hash ^ word) * 1099511628211ull;
    return hash ^ (hash >> 32);   // else the high bits would never count in the low ones
}

// One engine at a time adds to a pack: a folder beside it, which only one can make.
class Turn {
public:
    explicit Turn(std::filesystem::path place) : place_(std::move(place)) {
        using namespace std::chrono_literals;
        constexpr auto TooOld = 10s;    // writing takes well under a second: its engine was killed
        constexpr int Refusals = 100;   // on Windows a folder just being removed cannot be made either
        const auto end = std::chrono::steady_clock::now() + 2 * TooOld;
        for (int refused = 0; refused < Refusals && std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(2ms)) {
            std::error_code error;
            if (std::filesystem::create_directory(place_, error)) {
                mine_ = true;
                return;
            }
            const auto since = std::filesystem::last_write_time(place_, error);
            if (error)
                ++refused;
            else if (std::filesystem::file_time_type::clock::now() - since > TooOld)
                std::filesystem::remove(place_, error);
        }
    }
    ~Turn() {
        std::error_code error;
        if (mine_)
            std::filesystem::remove(place_, error);
    }
    Turn(const Turn &) = delete;
    Turn &operator=(const Turn &) = delete;
    explicit operator bool() const { return mine_; }

private:
    std::filesystem::path place_;
    bool mine_ = false;
};

template <typename T>
void put_bytes(std::ostream &file, const T *data, std::size_t count) {
    file.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(count * sizeof(T)));
}

template <typename T>
bool get_bytes(std::istream &file, T *data, std::size_t count) {
    return static_cast<bool>(file.read(reinterpret_cast<char *>(data), static_cast<std::streamsize>(count * sizeof(T))));
}

std::uint64_t block_checksum(std::uint64_t key, const void *head, std::size_t head_size, const void *body, std::size_t body_size) {
    return checksum(body, body_size, checksum(head, head_size, key));
}

}  // namespace

std::uint64_t checksum(const void *data, std::size_t size, std::uint64_t seed) {
    // Eight sums side by side: one alone waits for each of its multiplications, and takes eight times as long.
    std::array<std::uint64_t, 8> sums;
    for (std::size_t i = 0; i < sums.size(); ++i)
        sums[i] = step(seed, i + 1);
    const char *at = static_cast<const char *>(data);
    std::uint64_t hash = step(seed, size);
    for (; size >= sizeof(sums); size -= sizeof(sums), at += sizeof(sums)) {
        std::array<std::uint64_t, 8> words;
        std::memcpy(words.data(), at, sizeof(words));
        for (std::size_t i = 0; i < sums.size(); ++i)
            sums[i] = step(sums[i], words[i]);
    }
    for (const std::uint64_t sum : sums)
        hash = step(hash, sum);
    while (size > 0) {
        const std::size_t some = std::min(size, sizeof(std::uint64_t));
        std::uint64_t word = 0;
        std::memcpy(&word, at, some);
        hash = step(hash, word);
        at += some;
        size -= some;
    }
    return hash;
}

Pack::Pack(std::filesystem::path file, std::string_view format)
    : path_(std::move(file)), format_(checksum(format.data(), format.size())) {
    open();
    read_index(file_, index_);
}

void Pack::open() {
    // Unbuffered, as every read is of a whole part. One library wants to be told before the file is open, one after.
    file_.rdbuf()->pubsetbuf(nullptr, 0);
    file_.open(path_, std::ios::binary);
    if (file_.is_open())
        file_.rdbuf()->pubsetbuf(nullptr, 0);
}

std::uint64_t Pack::read_index(std::istream &file, Index &index) const {
    index.clear();
    Head head;
    file.clear();
    file.seekg(0);
    if (!get_bytes(file, &head, 1) || std::memcmp(head.magic, Magic, sizeof(Magic)) != 0 || head.format != format_)
        return sizeof(Head);
    file.seekg(0, std::ios::end);
    const std::uint64_t size = static_cast<std::uint64_t>(file.tellg());
    if (head.index > size || head.count > (size - head.index) / sizeof(Entry))
        return sizeof(Head);
    std::vector<Entry> entries(static_cast<std::size_t>(head.count));
    file.seekg(static_cast<std::streamoff>(head.index));
    if (!get_bytes(file, entries.data(), entries.size()) ||
        head.check != block_checksum(0, &head, offsetof(Head, check), entries.data(), entries.size() * sizeof(Entry)))
        return sizeof(Head);
    index.reserve(entries.size());
    for (const Entry &entry : entries)
        index.emplace(entry.key, entry);
    return head.index + head.count * sizeof(Entry);
}

const Pack::Entry *Pack::find(std::uint64_t key) const {
    const auto found = index_.find(key);
    return found == index_.end() ? nullptr : &found->second;
}

bool Pack::read(const Entry &entry, void *head, void *body) {
    if (const auto added = added_.find(entry.key); added != added_.end()) {
        std::ranges::copy(added->second.head, static_cast<char *>(head));
        std::ranges::copy(added->second.body, static_cast<char *>(body));
        return true;
    }
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(entry.offset));
    return get_bytes(file_, static_cast<char *>(head), static_cast<std::size_t>(entry.head)) &&
           get_bytes(file_, static_cast<char *>(body), static_cast<std::size_t>(entry.body)) &&
           block_checksum(entry.key, head, static_cast<std::size_t>(entry.head), body, static_cast<std::size_t>(entry.body)) == entry.check;
}

void Pack::put(std::uint64_t key, std::vector<char> head, std::vector<char> body) {
    Entry &entry = index_[key];   // all zero when it is new
    const auto earlier = added_.find(key);
    const std::uint64_t replaces = earlier == added_.end() ? entry.offset : earlier->second.replaces;
    entry = {key, replaces, head.size(), body.size(), block_checksum(key, head.data(), head.size(), body.data(), body.size())};
    added_.insert_or_assign(key, Added{std::move(head), std::move(body), replaces});
}

int Pack::write() {
    if (added_.empty())
        return 0;
    std::filesystem::path place = path_;
    place += ".lock";
    const Turn turn(std::move(place));
    if (!turn)
        return 0;
    std::fstream file(path_, std::ios::in | std::ios::out | std::ios::binary);
    if (!file.is_open()) {
        std::ofstream(path_, std::ios::binary);
        file.open(path_, std::ios::in | std::ios::out | std::ios::binary);
    }

    Index index;   // with what other engines added
    std::uint64_t end = read_index(file, index);
    file.clear();
    file.seekp(static_cast<std::streamoff>(end));
    int written = 0;
    for (const auto &[key, block] : added_) {
        const auto there = index.find(key);
        if (there != index.end() && there->second.offset != block.replaces)
            continue;
        Entry entry = index_.at(key);
        entry.offset = end;
        put_bytes(file, block.head.data(), block.head.size());
        put_bytes(file, block.body.data(), block.body.size());
        end += entry.head + entry.body;
        index.insert_or_assign(key, entry);
        ++written;
    }
    std::vector<Entry> entries;
    entries.reserve(index.size());
    for (const auto &[key, entry] : index)
        entries.push_back(entry);
    put_bytes(file, entries.data(), entries.size());
    Head head{{}, format_, end, entries.size(), 0};
    std::memcpy(head.magic, Magic, sizeof(Magic));
    head.check = block_checksum(0, &head, offsetof(Head, check), entries.data(), entries.size() * sizeof(Entry));
    if (!file.flush())
        return 0;   // the head still points to the index from before
    file.seekp(0);
    put_bytes(file, &head, 1);
    if (!file.flush())
        return 0;
    index_ = std::move(index);
    added_.clear();
    if (!file_.is_open())
        open();
    return written;
}

}  // namespace kept
