#include "world.hpp"

namespace reck2::snapshot {

namespace {

class Writer final : public CKSnapshotWriter {
public:
    explicit Writer(Bytes& data) : data_(data) {}
    CKBOOL Write(const void* data, CKDWORD n) override {
        if ((n && !data) || n > UINT32_MAX - data_.size() || n > data_.max_size() - data_.size())
            bad = true;
        if (bad) return FALSE;
        auto* p = static_cast<const unsigned char*>(data);
        if (n) data_.insert(data_.end(), p, p + n);
        return TRUE;
    }
    bool bad = false;
private:
    Bytes& data_;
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

void save_support(std::vector<Section>& sections, Issues& issues) {
    for (auto& section : sections) {
        if (!section.support) continue;
        Writer out(section.bytes);
        if (auto error = section.support->Save(out))
            issues.push_back({nullptr, section.owner, error});
        else if (out.bad)
            issues.push_back({nullptr, section.owner, "invalid section write"});
    }
}

std::string read_support(const std::vector<Section>& sections, bool apply) {
    for (auto& section : sections) {
        if (!section.support) continue;
        Reader in(section.bytes);
        auto error = apply ? section.support->Load(in) : section.support->Check(in);
        if (error || in.bad || in.Remaining())
            return std::string(section.owner->GetName() ? section.owner->GetName() : "manager") + " " +
                   (error ? error : "invalid section read");
    }
    return {};
}

}  // namespace reck2::snapshot
