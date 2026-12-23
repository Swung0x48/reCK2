// The state of all scripts of a CKContext as one block of bytes (reck2/image/script_image.hpp), kept current by what CK2
// says it writes: a script that did not run and that nobody wrote to costs nothing. The state stays in CK's objects; the
// block is a copy. What is in it: flags and last execution time of every behavior, the flags of its ports, delays, marks
// and waiting list of its links, and the value of every parameter the host calls plain. Values that are addresses or own
// memory, and what blocks keep outside their parameters, are the host's to save.
//
// One per context, made by the host and used in the thread that runs the context, between two ticks. It takes the
// CKScriptWatcher of every behavior. The context's one CKScriptListener is the caller's, who passes every message on to
// this. It hears nothing of scripts run by a CKGraphExecutor, or of what block kernels write unless their Links announce.
#pragma once

#include "CKAll.h"
#include "reck2/image/script_image.hpp"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class CKScriptImage final : public CKScriptListener {
public:
    // plain: whether the bytes of a parameter are its value, which the host knows; asked for every layout.
    CKScriptImage(CKContext *context, bool (*plain)(CKParameter *));
    ~CKScriptImage();
    CKScriptImage(const CKScriptImage &) = delete;
    CKScriptImage &operator=(const CKScriptImage &) = delete;

    // Reads again what may have changed since the last call. The other functions do it themselves.
    void Refresh();
    // The items the last Refresh read.
    const std::vector<uint32_t> &LastRead() const { return m_Read; }
    // How often the layout was made.
    int Relaid() const { return m_Relaid; }

    void Save(reck2::image::Saved &out);
    // Whether the copy was made of these scripts, with the same wiring and functions. If not, `why` names one that
    // differs.
    bool Accepts(const reck2::image::Saved &saved, std::string &why);
    // Writes back what differs, and says so through CK2's messages. False, with nothing written: what Accepts refuses,
    // or a value without a script that the copy holds is gone.
    bool Restore(const reck2::image::Saved &saved, std::string &why);

    const std::shared_ptr<const reck2::image::Layout> &Layout() const { return m_Layout; }
    const std::vector<uint8_t> &Block() const { return m_Block; }

    // From CK2.
    void Edited(CKObject *) override { m_Stale = true; }
    void Deleted(CKObject *what) override;
    void Relocated(CKParameter *) override {}   // the block has no address in it, and Written follows
    void Read() override {}                     // nothing is put off
    void Restored() override { m_AllDirty = true; }
    void Written(CKParameter *what) override;
    void Lent(CKParameter *what) override;

private:
    struct Watcher final : CKScriptWatcher {
        CKScriptImage *Image = nullptr;
        uint32_t Item = 0;
        void Moved() override { Image->Mark(Item); }
        void Read() override {}
    };

    void Mark(uint32_t item) {
        if (m_Dirty[item]) return;
        m_Dirty[item] = 1;
        m_DirtyList.push_back(item);
    }
    void MakeLayout();
    void ReadItem(uint32_t item);
    // An item to write, by its place in the live layout.
    struct Change {
        uint32_t Item;
        std::span<const uint8_t> Bytes;
    };
    bool FindChanges(const reck2::image::Saved &saved, std::vector<Change> &out, std::string &why) const;
    void WriteItem(const Change &change);
    int ObjectCount() const;

    CKContext *m_Context;
    bool (*m_Plain)(CKParameter *);
    std::shared_ptr<const reck2::image::Layout> m_Layout;
    std::vector<uint8_t> m_Block;
    std::vector<CKObject *> m_Objects;      // by item
    std::vector<Watcher> m_Watchers;
    std::vector<uint32_t> m_ItemOfId;       // of the parameters
    std::vector<CKObject *> m_Known;        // sorted: whose deletion changes the layout
    std::unordered_map<uint32_t, uint32_t> m_Room;   // by object: more room than its state needed when laid out
    std::vector<uint8_t> m_Dirty;           // by item, and the items in the order they were marked
    std::vector<uint32_t> m_DirtyList;
    std::vector<uint32_t> m_Read;
    std::vector<uint8_t> m_Scratch;
    int m_Count = 0;                        // objects when the layout was made
    int m_Relaid = 0;
    bool m_Stale = true;
    bool m_AllDirty = false;
};
