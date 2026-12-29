#ifndef PHYSICS_RT_HULLSTORE_H
#define PHYSICS_RT_HULLSTORE_H

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ivp_compact_surface.hxx"
#include "PhysicsHullProvider.h"

// Collision surfaces kept in a folder, one file each, so that a level loaded once does not compute them again.  A host
// that wants this makes one and hands it to CKIpionManager::SetHullStore; it belongs to that host and its one engine.
// Any number of engines, in any number of processes, may use the same folder at the same time.
//
// A file is a head (format, build id, the surface's whole input: GetHullInputs), the size and the checksum
// of the surface, and its bytes.  It is named by the head's hash and used only when the head is the wanted one byte for
// byte and the rest is whole; any other file counts as missing, and the surface built instead replaces it.  The checksum
// goes on from the head's hash, so a surface under another input's head is refused too.  The build id stands for the
// pinned sources, the patches and the recipe, not for the compiler or for sources edited in place: use an empty folder
// after such a change.
class PhysicsHullStore final : public PhysicsHullProvider
{
public:
    PhysicsHullStore(const std::filesystem::path &folder, const std::string &build)
        : m_Folder(folder), m_Format("BMMO hull 2 " + build + "\n")
    {
        std::random_device random;
        char tag[32];
        snprintf(tag, sizeof(tag), ".%08x%08x.part", random(), random());
        m_PartSuffix = tag;
    }

    // A copy of the surface kept for this input (free it with ivp_free_aligned), or null.
    IVP_Compact_Surface *Load(const XArray<XBYTE> &inputs) override
    {
        const std::vector<unsigned char> head = Head(inputs);
        const uint64_t key = Hash(head.data(), head.size());
        std::ifstream in(File(key), std::ios::binary | std::ios::ate);
        if (!in)
            return NULL;
        std::vector<unsigned char> file((size_t)in.tellg());
        in.seekg(0);
        in.read((char *)file.data(), (std::streamsize)file.size());

        const size_t start = head.size() + sizeof(Tail);
        Tail tail;
        if (in && file.size() > start && memcmp(file.data(), head.data(), head.size()) == 0)
        {
            const unsigned char *bytes = file.data() + start;
            const size_t size = file.size() - start;
            memcpy(&tail, bytes - sizeof(tail), sizeof(tail));
            if (tail.size == size && tail.checksum == Hash(bytes, size, key))
            {
                IVP_Compact_Surface *surface = (IVP_Compact_Surface *)ivp_malloc_aligned(size, 16);
                if (surface)
                    memcpy(surface, bytes, size);
                ++m_Taken;
                return surface;
            }
        }
        ++m_Refused;
        return NULL;
    }

    // Keeps a surface just built.  Written beside its name and moved there, so no reader sees half a file.  A failure
    // (a full disk, another engine reading the file) only means that a later load builds the surface again.
    void Save(const XArray<XBYTE> &inputs, const IVP_Compact_Surface *surface) override
    {
        const std::vector<unsigned char> head = Head(inputs);
        const uint64_t key = Hash(head.data(), head.size());
        const size_t size = surface->get_size();
        const Tail tail = {size, Hash(surface, size, key)};
        const std::filesystem::path file = File(key);
        std::filesystem::path part = file;
        part += m_PartSuffix;

        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write((const char *)head.data(), (std::streamsize)head.size());
        out.write((const char *)&tail, sizeof(tail));
        out.write((const char *)surface, (std::streamsize)size);
        out.close();
        std::error_code error;
        if (out)
            std::filesystem::rename(part, file, error);
        if (!out || error)
            std::filesystem::remove(part, error);
        else
            ++m_Kept;
    }

    // For the host's report: surfaces taken from the folder, files there that could not be used, files written.
    int m_Taken = 0;
    int m_Refused = 0;
    int m_Kept = 0;

private:
    struct Tail
    {
        uint64_t size;
        uint64_t checksum;
    };

    std::vector<unsigned char> Head(const XArray<XBYTE> &inputs) const
    {
        const uint64_t size = static_cast<uint64_t>(inputs.Size());
        std::vector<unsigned char> head(m_Format.size() + sizeof(size) + static_cast<size_t>(size));
        memcpy(&head[0], m_Format.data(), m_Format.size());
        memcpy(&head[m_Format.size()], &size, sizeof(size));
        memcpy(&head[m_Format.size() + sizeof(size)], inputs.Begin(), static_cast<size_t>(size));
        return head;
    }

    std::filesystem::path File(uint64_t key) const
    {
        char name[32];
        snprintf(name, sizeof(name), "%016llx.hull", (unsigned long long)key);
        return m_Folder / name;
    }

    // FNV-1a over words of 8 bytes, each step folded so the high bits count too.  Every step is one to one in the hash
    // so far and in the word, so a change within one word never goes unnoticed.
    static uint64_t Hash(const void *data, size_t size, uint64_t hash = 1469598103934665603ull)
    {
        for (size_t at = 0; at < size; at += 8)
        {
            uint64_t word = 0;
            memcpy(&word, (const unsigned char *)data + at, size - at < 8 ? size - at : 8);
            hash = (hash ^ word) * 1099511628211ull;
            hash ^= hash >> 32;
        }
        return hash;
    }

    std::filesystem::path m_Folder;
    std::string m_Format;
    std::string m_PartSuffix;
};

#endif // PHYSICS_RT_HULLSTORE_H
