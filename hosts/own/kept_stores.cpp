#include "kept_stores.h"

#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>
#include <system_error>
#include <utility>

#include "VxMemoryMappedFile.h"
#include "ivp_compact_surface.hxx"

namespace kept {
namespace {

std::uint64_t key_of(std::string_view bytes) { return checksum(bytes.data(), bytes.size()); }
std::uint64_t key_of(const XArray<XBYTE> &bytes) { return checksum(bytes.Begin(), static_cast<std::size_t>(bytes.Size())); }

std::filesystem::path hull_pack(const std::filesystem::path &folder, std::string_view build) {
    char name[40];
    std::snprintf(name, sizeof(name), "hulls-%016llx.pack", static_cast<unsigned long long>(key_of(build)));
    return folder / name;
}

template <typename T>
std::vector<char> bytes_of(const T *data, std::size_t size) {
    const char *begin = reinterpret_cast<const char *>(data);
    return {begin, begin + size};
}

}  // namespace

Files::Files(const std::filesystem::path &folder) : pack_(folder / "files.pack", "files 1") {}

bool Files::look_up(CKSTRING filename) {
    path_.clear();
    std::error_code error;
    std::filesystem::path path;
    try {
        path = std::filesystem::absolute(filename, error).lexically_normal();
    } catch (const std::system_error &) {   // not a name in this system's encoding
        return false;
    }
    if (error)
        return false;
    const std::filesystem::directory_entry file(path, error);
    if (error || !file.is_regular_file(error))
        return false;
    source_.size = file.file_size(error);
    if (error)
        return false;
    source_.changed = static_cast<std::int64_t>(file.last_write_time(error).time_since_epoch().count());
    if (error)
        return false;
    const std::u8string text = path.u8string();
    path_.assign(text.begin(), text.end());
    return true;
}

char *Files::Load(CKSTRING filename, int &size) {
    const Pack::Entry *found = look_up(filename) ? pack_.find(key_of(path_)) : nullptr;
    if (!found)
        return nullptr;
    const Pack::Entry entry = *found;
    if (entry.head == sizeof(Source) + path_.size() && entry.body <= INT_MAX) {
        std::vector<char> head(static_cast<std::size_t>(entry.head));
        std::unique_ptr<char[]> form(new char[static_cast<std::size_t>(entry.body)]);
        Source kept;
        const bool whole = pack_.read(entry, head.data(), form.get());
        std::memcpy(&kept, head.data(), sizeof(kept));
        bool same = whole && std::memcmp(head.data() + sizeof(kept), path_.data(), path_.size()) == 0 && kept.size == source_.size;
        if (same && kept.changed != source_.changed) {
            VxMemoryMappedFile file(filename);
            same = file.GetErrorType() == CK_OK && file.GetFileSize() == kept.size && checksum(file.GetBase(), file.GetFileSize()) == kept.checksum;
            if (same) {   // the next run need not read it
                std::memcpy(head.data() + offsetof(Source, changed), &source_.changed, sizeof(source_.changed));
                pack_.put(entry.key, std::move(head), bytes_of(form.get(), static_cast<std::size_t>(entry.body)));
            }
        }
        if (same) {
            ++taken;
            size = static_cast<int>(entry.body);
            return form.release();
        }
    }
    ++refused;
    return nullptr;
}

void Files::Keep(CKSTRING, const char *file, int file_size, const char *form, int form_size) {
    ++unpacked;
    if (path_.empty() || source_.size != static_cast<std::uint64_t>(file_size))   // it changes just now
        return;
    source_.checksum = checksum(file, static_cast<std::size_t>(file_size));
    std::vector<char> head = bytes_of(&source_, sizeof(source_));
    head.insert(head.end(), path_.begin(), path_.end());
    pack_.put(key_of(path_), std::move(head), bytes_of(form, static_cast<std::size_t>(form_size)));
}

Hulls::Hulls(const std::filesystem::path &folder, std::string_view build, bool keeps)
    : pack_(hull_pack(folder, build), build), keeps_(keeps) {}

IVP_Compact_Surface *Hulls::Load(const XArray<XBYTE> &inputs) {
    const Pack::Entry *found = pack_.find(key_of(inputs));
    if (!found)
        return nullptr;
    const auto size = static_cast<std::size_t>(inputs.Size());
    if (found->head == size && found->body > 0 && found->body <= INT_MAX) {
        kept_inputs_.resize(size);
        void *surface = ivp_malloc_aligned(static_cast<int>(found->body), 16);
        if (surface && pack_.read(*found, kept_inputs_.data(), surface) && std::memcmp(kept_inputs_.data(), inputs.Begin(), size) == 0) {
            ++taken;
            return static_cast<IVP_Compact_Surface *>(surface);
        }
        ivp_free_aligned(surface);
    }
    ++refused;
    return nullptr;
}

void Hulls::Save(const XArray<XBYTE> &inputs, const IVP_Compact_Surface *surface) {
    ++built;
    if (keeps_)
        pack_.put(key_of(inputs), bytes_of(inputs.Begin(), static_cast<std::size_t>(inputs.Size())), bytes_of(surface, static_cast<std::size_t>(surface->get_size())));
}

}  // namespace kept

namespace studio_tools {

std::unique_ptr<Files> files(const std::filesystem::path& folder) {
    return std::make_unique<kept::Files>(folder);
}

std::unique_ptr<Hulls> hulls(const std::filesystem::path& folder, std::string_view build, bool keep) {
    return std::make_unique<kept::Hulls>(folder, build, keep);
}

}  // namespace studio_tools
