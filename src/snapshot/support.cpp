#include "world.hpp"

namespace reck2::snapshot {

namespace {

class Writer final : public CKSnapshotWriter {
public:
    Writer(const SharedBytes& last, CKQWORD scripts) : out_(last), scripts_(scripts) {}
    CKBOOL Write(const void* data, CKDWORD n) override {
        if ((n && !data) || n > UINT32_MAX - size_) bad = true;
        if (bad) return FALSE;
        out_.add(data, n);
        size_ += n;
        return TRUE;
    }
    CKQWORD GetBehaviorVersion() const override { return scripts_; }
    SharedBytes finish() { return out_.finish(); }
    bool bad = false;
private:
    SharedBytes::Writer out_;
    CKDWORD size_ = 0;
    CKQWORD scripts_;
};

class Reader final : public CKSnapshotReader {
public:
    Reader(const SharedBytes& data, CKQWORD scripts) : data_(data), scripts_(scripts) {}
    CKDWORD Remaining() const override { return static_cast<CKDWORD>(data_.size() - at_); }
    CKBOOL Read(void* data, CKDWORD n) override {
        if ((n && !data) || n > Remaining()) bad = true;
        if (bad) return FALSE;
        data_.read(at_, data, n);
        at_ += n;
        return TRUE;
    }
    CKBOOL Skip(CKDWORD n) override {
        if (n > Remaining()) bad = true;
        if (bad) return FALSE;
        at_ += n;
        return TRUE;
    }
    CKQWORD GetBehaviorVersion() const override { return scripts_; }
    void OwnStateOnly() override { own_only = true; }
    bool bad = false, own_only = false;
private:
    const SharedBytes& data_;
    size_t at_ = 0;
    CKQWORD scripts_;
};

}  // namespace

void save_support(World& world, std::vector<Section>& sections, Issues& issues) {
    world.sections.resize(sections.size());
    for (size_t i = 0; i < sections.size(); ++i) {
        auto& section = sections[i];
        if (!section.support) continue;
        Writer out(world.sections[i], world.scripts.version());
        if (auto error = section.support->Save(out))
            issues.push_back({nullptr, section.owner, error});
        else if (out.bad)
            issues.push_back({nullptr, section.owner, "invalid section write"});
        section.bytes = world.sections[i] = out.finish();
    }
}

std::string read_support(const World& world, const std::vector<Section>& sections, bool apply, bool* own_only) {
    if (own_only) *own_only = true;
    for (auto& section : sections) {
        if (!section.support) continue;
        Reader in(section.bytes, world.scripts.version());
        auto error = apply ? section.support->Load(in) : section.support->Check(in);
        if (error || in.bad || in.Remaining())
            return std::string(section.name()) + " " +
                   (error ? error : "invalid section read");
        if (own_only) *own_only &= in.own_only;
    }
    return {};
}

bool same_support(const World& world, const Section& a, const Section& b) {
    if (a.bytes == b.bytes) return true;
    Reader x(a.bytes, world.scripts.version()), y(b.bytes, world.scripts.version());
    return a.support && a.support->SameState(x, y);
}

}  // namespace reck2::snapshot
