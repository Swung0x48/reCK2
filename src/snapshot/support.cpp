#include "world.hpp"

namespace reck2::snapshot {

namespace {

class Writer final : public CKSnapshotWriter {
public:
    Writer(Bytes& buffer, CKQWORD scripts) : out_(buffer), scripts_(scripts) {}
    CKBOOL Write(const void* data, CKDWORD n) override {
        if ((n && !data) || n > UINT32_MAX - written().size()) bad = true;
        if (bad) return FALSE;
        out_.bytes(const_cast<void*>(data), n);
        return TRUE;
    }
    CKQWORD GetBehaviorVersion() const override { return scripts_; }
    std::span<const unsigned char> written() const { return out_.written(); }
    bool bad = false;
private:
    Archive out_;
    CKQWORD scripts_;
};

class Reader final : public CKSnapshotReader {
public:
    explicit Reader(const Bytes& data) : left_(data) {}
    CKDWORD Remaining() const override { return static_cast<CKDWORD>(left_.size()); }
    CKBOOL Read(void* data, CKDWORD n) override {
        if ((n && !data) || n > Remaining()) bad = true;
        if (bad) return FALSE;
        if (n) std::memcpy(data, left_.data(), n);
        left_ = left_.subspan(n);
        return TRUE;
    }
    bool bad = false;
private:
    std::span<const unsigned char> left_;
};

}  // namespace

void save_support(World& world, std::vector<Section>& sections, Issues& issues) {
    for (auto& section : sections) {
        if (!section.support) continue;
        Writer out(world.buffer, world.scripts.version());
        if (auto error = section.support->Save(out))
            issues.push_back({nullptr, section.owner, error});
        else if (out.bad)
            issues.push_back({nullptr, section.owner, "invalid section write"});
        section.bytes.assign(out.written().begin(), out.written().end());
    }
}

std::string read_support(const std::vector<Section>& sections, bool apply) {
    for (auto& section : sections) {
        if (!section.support) continue;
        Reader in(section.bytes);
        auto error = apply ? section.support->Load(in) : section.support->Check(in);
        if (error || in.bad || in.Remaining())
            return std::string(section.name()) + " " +
                   (error ? error : "invalid section read");
    }
    return {};
}

}  // namespace reck2::snapshot
