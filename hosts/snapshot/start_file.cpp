#include "start_file.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <sstream>

#include "CKAll.h"
#include "CKIpionManager.h"
#include "headless_engine.hpp"
#include "host_needs.h"
#include "ivu_x87.hxx"
#include "physics/physics_state.hpp"
#include "reck2/blocks/changes.hpp"
#include "reck2/own/byte_stream.hpp"

// Functions that blocks of an old version, or with some settings, give themselves when they are loaded.
int Counter(const CKBehaviorContext &);
int InterpolatorFloat(const CKBehaviorContext &);
int InterpolatorInt(const CKBehaviorContext &);
int InterpolatorVector(const CKBehaviorContext &);
int Interpolator2DVector(const CKBehaviorContext &);
int InterpolatorColor(const CKBehaviorContext &);
int ColorHSVInterpolator(const CKBehaviorContext &);
int InterpolatorMatrix(const CKBehaviorContext &);
int InterpolatorQuaternion(const CKBehaviorContext &);
int InterpolatorRectangle(const CKBehaviorContext &);
int TTReadKey(const CKBehaviorContext &);
// Those of the Player's boot script edits.
CKBEHAVIORFCT HotfixFunction(const char *name);

namespace snapshot {

namespace {

namespace fs = std::filesystem;

const std::pair<const char *, CKBEHAVIORFCT> kOfBlocks[] = {
    {"Counter", Counter}, {"InterpolatorFloat", InterpolatorFloat}, {"InterpolatorInt", InterpolatorInt},
    {"InterpolatorVector", InterpolatorVector}, {"Interpolator2DVector", Interpolator2DVector},
    {"InterpolatorColor", InterpolatorColor}, {"ColorHSVInterpolator", ColorHSVInterpolator},
    {"InterpolatorMatrix", InterpolatorMatrix}, {"InterpolatorQuaternion", InterpolatorQuaternion},
    {"InterpolatorRectangle", InterpolatorRectangle}, {"TTReadKey", TTReadKey}};

// The functions blocks run beside their prototypes' ones, by names that are the same in every build. A new one is not
// written until it has a line here.
class HostFunctions final : public reck2::own::FunctionNames {
public:
    using Function = reck2::own::Engine::Function;
    HostFunctions() : known_(std::begin(kOfBlocks), std::end(kOfBlocks)) {
        for (const char *const name : {"ListDriver", "ListScreenModes"})
            known_.emplace_back(std::string("hotfix ") + name, HotfixFunction(name));
        for (const char *const name : {"random_block", "explosion_set_position"})
            known_.emplace_back(name, bmmo::physics::patched_block_function(name));
    }

    reck2::program::Name name(Function function) override {
        for (const auto &[name, known] : known_)
            if (reinterpret_cast<Function>(known) == function) return name;
        return std::nullopt;
    }
    Function function(const std::string &name) override {
        for (const auto &[known, function] : known_)
            if (known == name) return reinterpret_cast<Function>(function);
        return nullptr;
    }

private:
    std::vector<std::pair<std::string, CKBEHAVIORFCT>> known_;
};

// In one go: megabytes that go through the stream's buffer cost milliseconds.
FileBytes read_file(const fs::path &path) {
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec) return {};
    FileBytes file{std::make_unique_for_overwrite<std::uint8_t[]>(size), size};
    std::ifstream in;
    in.rdbuf()->pubsetbuf(nullptr, 0);
    in.open(path, std::ios::binary);
    in.read(reinterpret_cast<char *>(file.at.get()), static_cast<std::streamsize>(size));
    return in ? std::move(file) : FileBytes();
}

// The files that are read before the level: the composition, the database and the objects. By their content.
std::string game_files(const fs::path &root) {
    std::vector<fs::path> files{root / "base.cmo", root / "Database.tdb"};
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(root / "3D Entities", ec))
        if (entry.is_regular_file()) files.push_back(entry.path());
    std::sort(files.begin(), files.end(), [](const fs::path &a, const fs::path &b) { return a.filename() < b.filename(); });
    std::ostringstream all;
    for (const fs::path &file : files) {
        all << "file " << file.filename().string() << ' ' << std::hex << checksum(read_file(file).bytes()) << std::dec << '\n';
    }
    return all.str();
}

std::string key(const StartSettings &s) { return "engine " RECK2_ENGINE_KEY "\nneeds " + s.needs + '\n' + s.settings + game_files(s.root); }

// The first line that differs, for whoever reads why.
std::string difference(const std::string &file, const std::string &here) {
    std::istringstream a(file), b(here);
    for (std::string x, y;;) {
        const bool more = static_cast<bool>(std::getline(a, x)), wanted = static_cast<bool>(std::getline(b, y));
        if (!more && !wanted) return "";
        if (!more || !wanted || x != y) return "made for '" + (more ? x : "nothing") + "', here it is '" + (wanted ? y : "nothing") + "'";
    }
}

// Without a separator at its end.
std::string folder_of(const fs::path &root) {
    std::error_code ec;
    return fs::weakly_canonical(root, ec).string();
}

}  // namespace

std::string write_start(bmmo::sim::headless_engine &engine, const StartSettings &settings, const StartState &state, const fs::path &to) {
    HostFunctions functions;
    FullFile file;
    file.key = key(settings);
    FullSnapshot all(*engine.context(), engine.render_context(), functions, settings.needs, folder_of(settings.root));
    if (std::string why = all.write(file); !why.empty()) return why;
    reck2::own::ByteWriter host;
    const IVP_X87_Control x87 = IVP_X87_Control::current();
    host.word(state.rand), host.word(static_cast<std::uint32_t>(engine.ticks()));
    host.word(static_cast<std::uint32_t>(x87.precision)), host.word(static_cast<std::uint32_t>(x87.rounding));
    file.sections["host"] = host.written();
    for (const auto &[name, bytes] : file.sections) std::fprintf(stderr, "start file: %s %zu bytes\n", name.c_str(), bytes.size());
    const Bytes bytes = file.bytes();
    std::ofstream out(to, std::ios::binary);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.flush() ? "" : "the file cannot be written";
}

std::string StartFile::open(const fs::path &file, const StartSettings &settings) {
    settings_ = settings;
    bytes_ = read_file(file);
    if (bytes_.size == 0) return "there is no such file";
    if (std::string why = file_.parse(bytes_.bytes()); !why.empty()) return why;
    return difference(file_.key, key(settings));
}

std::string StartFile::start(bmmo::sim::headless_engine &engine, StartState &state) {
    HostFunctions functions;
    if (!file_.sections.contains("host")) return "no section 'host'";
    engine.start_empty();
    FullSnapshot all(*engine.context(), engine.render_context(), functions, settings_.needs, folder_of(settings_.root));
    if (std::string why = all.read(file_); !why.empty()) return why;
    host_needs::loaded(engine.context());
    engine.changes().restored(*engine.context());
    reck2::own::ByteReader host(file_.sections.at("host"));
    state.rand = host.word();
    engine.set_ticks(host.word());
    IVP_X87_Control x87 = IVP_X87_Control::current();
    x87.precision = static_cast<decltype(x87.precision)>(host.word());
    x87.rounding = static_cast<decltype(x87.rounding)>(host.word());
    IVP_X87_Control::set(x87);
    return host.at_end() ? "" : "the host's numbers end elsewhere";
}

}  // namespace snapshot
