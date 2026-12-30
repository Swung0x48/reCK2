// Studio's script snapshot interface for a player built with CK2's own classes.
// Never linked with the reCK2 implementation of this interface.
#pragma once

#include "ck_script_image.h"

namespace reck2::own {

struct EngineSnapshot {
    image::Saved scripts;
    std::vector<uint32_t> frame;
    size_t bytes() const { return scripts.block.size() + frame.size() * sizeof(uint32_t); }
};

class EngineSnapshots {
public:
    explicit EngineSnapshots(CKContext &context);
    ~EngineSnapshots();
    void take(EngineSnapshot &into);
    void renumbered(CKObject &object) { image_.Edited(&object); }
    std::vector<CKParameter *> addresses(const EngineSnapshot &) const;
    std::optional<std::string> check(const EngineSnapshot &from);
    std::optional<std::string> put_back(const EngineSnapshot &from);
    std::optional<std::string> compare(const EngineSnapshot &a, const EngineSnapshot &b) const;

    // For the state comparison, read CK's objects directly.
    void export_parts(std::vector<uint8_t> &behaviors, std::vector<uint8_t> &links, std::vector<uint8_t> &values);
    bool verify(std::string &error);

private:
    CKContext &ck_;
    CKScriptImage image_;
};

}  // namespace reck2::own
