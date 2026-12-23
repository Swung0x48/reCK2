#pragma once

// One CKContext with a small scene and one block in it. The check makes two
// of them, alike to the last object id, and gives the block's own function to
// one and its kernel to the other.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/blocks/call.hpp"

namespace block_check {

// splitmix64; both worlds draw the same numbers.
class Random {
public:
    explicit Random(std::uint64_t seed) : state_(seed) {}
    std::uint64_t next();
    int below(int n) { return static_cast<int>(next() % static_cast<std::uint64_t>(n)); }
    bool chance(int percent) { return below(100) < percent; }
    // Ordinary values, and one in ten, when wild, a zero, infinity, NaN,
    // denormal or a random pattern.
    float number(bool wild);
    int integer(bool wild);

private:
    std::uint64_t state_;
};

class World {
public:
    // picture: with something to draw the scene in, and a mouse that moves.
    explicit World(int render_engine, bool picture = false);
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    CKContext* context() const { return context_; }
    CKBehavior* block() const { return block_; }
    CKBehavior* script() const { return script_; }

    // An empty scene, its objects, and the block, wired as `random` says.
    // defaults: with the values its prototype declares, for good.
    // False when the block cannot be made.
    bool build(CKGUID block, const std::function<void(World&, Random&)>& prepare, bool defaults, Random& random);

    // From now on execute() runs the kernel, reading through a link: by an
    // instruction (lean::KernelCall) when the block has a row in the block
    // table, else installed in the place of the block's function. The link is
    // kept from call to call and made again only when patch 0105 said that it
    // is no longer true.
    void install(const reck2::blocks::Kernel& kernel, const std::vector<reck2::blocks::Kernel>& kernels);

    // New input values, port and key states, now and then a new wire; one
    // frame for the managers.
    // one_input: at most one input port is active.
    void stir(Random& random, bool wild, bool one_input);
    bool by_instruction() const { return site_.kernel != nullptr; }
    // One call, by CKBehavior::Execute or by the instruction; its result.
    int execute(float delta);
    // What the graph does with the outputs after CKBehavior::Execute.
    void scan();
    // After the instruction: what it handed over, what it owes, its outputs
    // opened after all.
    const reck2::lean::KernelResult& result() const { return result_; }
    void repay();
    void leave_open();

    // The inputs and the outputs whose ports are active in CK's objects.
    std::uint64_t active_inputs() const;
    std::uint64_t active_outputs() const;

    // The values of the block's parameters and of what hangs on them.
    void observe(std::string& out) const;
    // The words of its ports, its flags, and what CK books of a call: the
    // list of the behaviours run in this frame and the counts.
    void observe_calls(std::string& out) const;
    // The saved state of every object.
    void observe_all(std::vector<std::string>& out) const;
    // The outputs that stir()'s frame opened: a message had come.
    std::uint64_t woken() const { return woken_; }
    // How many times execute() made a link.
    int links_made() const { return links_made_; }

    // For this block no input is ever without a source.
    void connect_every_input() { connected_ = true; }
    // The scene into the picture: the 2D entities in the mouse's reach, some of
    // the 3D objects as floors.
    void arrange(Random& random);
    // A value for a parameter, by its type.
    void set_value(CKParameter* p, Random& random, bool wild);
    // A parameter that a script could feed the block's input with.
    CKParameterLocal* source(CKGUID type);
    CKObject* pick(CK_CLASSID kind, Random& random) const;

private:
    class Listener;

    void make_objects(Random& random);
    int floor_attribute() const;
    void wire(Random& random);
    void feed(CKParameterIn* input, Random& random);
    void drain(CKParameterOut* output, Random& random);

    CKContext* context_ = nullptr;
    CKBehavior* script_ = nullptr;
    CKBehavior* block_ = nullptr;
    CK_ID block_id_ = 0;
    std::vector<CK_ID> objects_;
    CKAttributeType first_attribute_ = 0;
    std::vector<CK_ID> sources_;   // what stir() gives new values
    std::vector<CK_ID> watched_;   // the parameters observe() reads
    CKRenderContext* picture_ = nullptr;
    std::uint64_t woken_ = 0;
    bool linked_ = false;
    int links_made_ = 0;
    reck2::blocks::Site site_;  // with a kernel: call_ runs it
    reck2::lean::KernelCall call_{};
    reck2::lean::KernelResult result_;
    bool defaults_ = false;
    bool connected_ = false;
    std::unique_ptr<Listener> listener_;
    std::unique_ptr<reck2::blocks::Link> link_;
};

// mouse.cpp: the input manager's plugin, and what its mouse does.
struct Mouse {
    Vx2DVector position;
    float wheel;
    CKBOOL down[4];
};
CKPluginInfo* input_plugin_info(int index);
Mouse& mouse(CKContext* context);

// CKStartUp and the engine's building blocks; the render engine's index.
int start_engine();

// CKBehavior's scan of a sub-behaviour's outputs (FindNextBehaviorsToExecute).
void scan_outputs(CKBehavior* graph, CKBehavior* block);

// The type's value is a pointer or a handle, different in two worlds.
bool is_pointer(CKParameter* p);

}  // namespace block_check
