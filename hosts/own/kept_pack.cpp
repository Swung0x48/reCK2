#include "kept_pack.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>
#include <utility>
#if defined(_WIN32)
#include <share.h>
#endif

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
bool put_bytes(std::FILE *file, const T *data, std::size_t count) {
    return std::fwrite(data, sizeof(T), count, file) == count;
}

template <typename T>
bool get_bytes(std::FILE *file, T *data, std::size_t count) {
    return std::fread(data, sizeof(T), count, file) == count;
}

// C's own takes a long, which has 32 bits on Windows.
bool seek(std::FILE *file, std::uint64_t offset, int from = SEEK_SET) {
#if defined(_WIN32)
    return _fseeki64(file, static_cast<long long>(offset), from) == 0;
#else
    return fseeko(file, static_cast<off_t>(offset), from) == 0;
#endif
}

std::uint64_t position(std::FILE *file) {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(_ftelli64(file));
#else
    return static_cast<std::uint64_t>(ftello(file));
#endif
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
    file_ = open("rb");
    if (file_)
        read_index(file_.get(), index_);
}

Pack::File Pack::open(const char *mode) const {
#if defined(_WIN32)
    File file(_wfsopen(path_.c_str(), std::wstring(mode, mode + std::strlen(mode)).c_str(), _SH_DENYNO));
#else
    File file(std::fopen(path_.c_str(), mode));
#endif
    if (file)
        std::setvbuf(file.get(), nullptr, _IONBF, 0);
    return file;
}

std::uint64_t Pack::read_index(std::FILE *file, Index &index) const {
    index.clear();
    Head head;
    if (!seek(file, 0) || !get_bytes(file, &head, 1) || std::memcmp(head.magic, Magic, sizeof(Magic)) != 0 || head.format != format_)
        return sizeof(Head);
    if (!seek(file, 0, SEEK_END))
        return sizeof(Head);
    const std::uint64_t size = position(file);
    if (head.index > size || head.count > (size - head.index) / sizeof(Entry))
        return sizeof(Head);
    std::vector<Entry> entries(static_cast<std::size_t>(head.count));
    if (!seek(file, head.index) || !get_bytes(file, entries.data(), entries.size()) ||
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
    return file_ && seek(file_.get(), entry.offset) &&
           get_bytes(file_.get(), static_cast<char *>(head), static_cast<std::size_t>(entry.head)) &&
           get_bytes(file_.get(), static_cast<char *>(body), static_cast<std::size_t>(entry.body)) &&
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
    File file = open("r+b");
    if (!file)
        file = open("w+b");
    if (!file)
        return 0;

    Index index;   // with what other engines added
    std::uint64_t end = read_index(file.get(), index);
    bool whole = seek(file.get(), end);
    int written = 0;
    for (const auto &[key, block] : added_) {
        const auto there = index.find(key);
        if (there != index.end() && there->second.offset != block.replaces)
            continue;
        Entry entry = index_.at(key);
        entry.offset = end;
        whole = whole && put_bytes(file.get(), block.head.data(), block.head.size()) &&
                put_bytes(file.get(), block.body.data(), block.body.size());
        end += entry.head + entry.body;
        index.insert_or_assign(key, entry);
        ++written;
    }
    std::vector<Entry> entries;
    entries.reserve(index.size());
    for (const auto &[key, entry] : index)
        entries.push_back(entry);
    whole = whole && put_bytes(file.get(), entries.data(), entries.size());
    Head head{{}, format_, end, entries.size(), 0};
    std::memcpy(head.magic, Magic, sizeof(Magic));
    head.check = block_checksum(0, &head, offsetof(Head, check), entries.data(), entries.size() * sizeof(Entry));
    if (!whole)
        return 0;   // the head still points to the index from before
    if (!seek(file.get(), 0) || !put_bytes(file.get(), &head, 1))
        return 0;
    index_ = std::move(index);
    added_.clear();
    if (!file_)
        file_ = open("rb");
    return written;
}

}  // namespace kept
