// Builds the small graphs of tests/data/ck_graphs.txt in a real CK2, runs them
// frame by frame and prints what happened (docs/spec/ck-graphs.md). Only the
// public CK API is used, so the same source runs against any CK2 that has it.
//
//   ck_graphs TABLE [CASE] [--pair] [--lean] [--kernels] [--check] [--leave]
//             [--stitch] [--modules DIR] [--print-modules DIR]
//
// --pair: two contexts at once, each case and the next frame by frame in turn;
// the output is the same. Built with a CK2 that has hosts/ck2/0108, 0114
// and 0118 (CMake: RECK2_LEAN), --lean runs the graphs as lean code, --kernels
// gives the blocks a kernel, this file's own block compiled against the views,
// which blocks::Links hangs on them and a body then calls; --check compares the
// code with the graph around every call, and each link in every frame; --leave
// with it takes every third chance to leave a body; the last lines on stderr
// count. In an engine with reCK2's script classes (own.cmake: RECK2_OWN) every
// graph runs by blocks::GraphRunner, without --lean, and what those classes do
// not keep, the e and t of the output, is never printed. There --modules runs
// the scripts by their printed code from DIR, where --print-modules prints them
// and reck2_aot --compile makes the library (docs/spec/native-code.md section
// 4); --stitch puts that code together from stencils in place of a library
// (section 10); --leave leaves either as often, with or without --check.
//
// CK objects are created and destroyed by CK2 only: the DLL may have another
// C run-time than this program.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "CKAll.h"
#ifdef RECK2_LEAN
#include "ck_host.hpp"
#include "reck2/blocks/links.hpp"
#endif
#ifdef RECK2_OWN
#include "../../src/classes/access.hpp"
#include "reck2/blocks/runner.hpp"
#include "reck2/blocks/shelf.hpp"
#endif

namespace {

using Words = std::vector<std::string>;

struct Action {
    int call = 0;  // 0: every call of the block, n: only its n-th
    Words words;
};

struct Case {
    std::string name;
    std::vector<Words> lines;                             // script, graph, block, link, limit
    std::map<std::string, std::vector<Action>> actions;   // of a block, after "|"
    std::map<std::string, std::vector<Action>> swapped;   // after a second "|"
    std::map<int, std::vector<Action>> before;            // what the host does before a frame
    int frames = 1;
};

// Ends the program: an exception would not leave a block, CK catches it there.
[[noreturn]] void fail(const std::string& what) {
    std::cout.flush();
    std::cerr << "ck_graphs: " << what << std::endl;
    std::exit(1);
}

char* text(const std::string& s) { return const_cast<char*>(s.c_str()); }

Words split(const std::string& s) {
    std::istringstream in(s);
    Words words;
    for (std::string w; in >> w;) words.push_back(w);
    return words;
}

std::vector<Action> parse_actions(const std::string& s) {
    std::vector<Action> actions;
    std::istringstream in(s);
    for (std::string part; std::getline(in, part, ';');) {
        Action action{0, split(part)};
        if (action.words.empty()) continue;
        if (action.words[0][0] == '@') {
            action.call = std::stoi(action.words[0].substr(1));
            action.words.erase(action.words.begin());
        }
        actions.push_back(action);
    }
    return actions;
}

std::vector<Case> read_table(const char* path) {
    std::ifstream in(path);
    if (!in) fail(std::string("cannot read ") + path);
    std::vector<Case> cases;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> parts;
        std::istringstream bars(line.substr(0, line.find('#')));
        for (std::string part; std::getline(bars, part, '|');) parts.push_back(part);
        const Words words = parts.empty() ? Words{} : split(parts[0]);
        if (words.empty()) continue;
        if (words[0] == "case") {
            cases.push_back({});
            cases.back().name = words.at(1);
            continue;
        }
        if (cases.empty()) fail("the table starts without a case");
        Case& c = cases.back();
        if (words[0] == "frames") {
            c.frames = std::stoi(words.at(1));
        } else if (words[0] == "before") {
            c.before[std::stoi(words.at(1))] = parse_actions(parts.at(1));
        } else {
            c.lines.push_back(words);
            if (parts.size() > 1) c.actions[words.at(1)] = parse_actions(parts[1]);
            if (parts.size() > 2) c.swapped[words.at(1)] = parse_actions(parts[2]);
        }
    }
    return cases;
}

// The run-time flags of a link, which CK keeps protected: 1 in the delayed list, 2 fired in this frame.
#ifdef RECK2_OWN
CKDWORD link_flags(CKBehaviorLink& link) {
    using reck2::own::Access;
    return Access::engine(link.GetCKContext()).scripts.nodes.countdown(Access::id(&link))->waiting;
}
#else
struct LinkFlags : CKBehaviorLink {
    static CKDWORD of(CKBehaviorLink& link) { return link.*(&LinkFlags::m_OldFlags); }
};
CKDWORD link_flags(CKBehaviorLink& link) { return LinkFlags::of(link); }

// The flags of a behavior, written as a host does that puts a state back.
struct BehaviorFlags : CKBehavior {
    static CKDWORD& of(CKBehavior& behavior) { return behavior.*(&BehaviorFlags::m_Flags); }
};
#endif

class Run;

struct Node {
    std::string name;
    Run* run = nullptr;
    CKBehavior* behavior = nullptr;
    CK_ID id = 0;
    std::string parent;
    bool keeps_inputs = false;
    int calls = 0;
    std::vector<Action> actions, swapped;
};

struct Link {
    std::string name;
    CKBehaviorLink* link = nullptr;
    CK_ID id = 0;
    CKBehavior* graph = nullptr;
    CKBehaviorIO *from = nullptr, *to = nullptr;
};

const struct {
    CKDWORD bit;
    char letter;
} BehaviorLetters[] = {
    {CKBEHAVIOR_ACTIVE, 'a'},
    {CKBEHAVIOR_WAITSFORMESSAGE, 'w'},
    {CKBEHAVIOR_TOPMOST, 't'},
    {CKBEHAVIOR_RESERVED0, 'q'},
    {CKBEHAVIOR_EXECUTEDLASTFRAME, 'e'},
    {CKBEHAVIOR_ACTIVATENEXTFRAME, 'A'},
    {CKBEHAVIOR_DEACTIVATENEXTFRAME, 'D'},
    {CKBEHAVIOR_RESETNEXTFRAME, 'R'},
    {CKDWORD(CKBEHAVIOR_LAUNCHEDONCE), 'l'},
};

class Run {
public:
    Run(CKContext& context, const Case& table, bool kernels, std::ostream& out)
        : ck_(context), case_(table), kernels_(kernels), out_(out) {}
    void begin();
    void frame(int frame);
    void end() {
#if defined(RECK2_LEAN) || defined(RECK2_OWN)  // whoever looked a GUID without a declaration up before: it has no prototype, that is all
        for (const auto& n : nodes_)
            if (alive(*n, n->behavior)) n->behavior->GetPrototype();
#endif
        ck_.SetInterfaceMode(FALSE, nullptr, nullptr);
    }
    int frames() const { return case_.frames; }

    template <class Block>
    int execute(Node& node, Block& block, bool swapped);
    void callback(Node& node, CKDWORD message) { log_ += " " + node.name + ":cb" + std::to_string(message); }
    void console() { log_ += " (message)"; }

private:
    void build();
    void add_block(const Words& w);
    void add_link(const Words& w);
    CKBeObject& owner(const std::string& name);
    Node& node(const std::string& name);
    Link& link(const std::string& name);
    CKBehaviorIO* port(const std::string& name);
    void connect(Link& link);
    void act(Node* self, const Words& w, bool& again);
    void edited(CKERROR error) {
        if (error != CK_OK) log_ += " !" + std::to_string(error);
    }
    template <class T>
    bool alive(const T& entry, CKObject* object) {
        return ck_.GetObject(entry.id) == object;
    }
    void print_log(const char* title);
    void print_state();

    CKContext& ck_;
    const Case& case_;
    const bool kernels_;
    std::vector<std::vector<char>> reused_;
    CKLevel* level_ = nullptr;
    std::map<std::string, CKBeObject*> owners_;
    std::vector<std::unique_ptr<Node>> nodes_;  // in the order of the table
    std::vector<std::unique_ptr<Link>> links_;
    std::string log_;
    std::ostream& out_;
};

// An access violation the compiler cannot see coming.
void crash() {
    volatile int* volatile nowhere = nullptr;
    *nowhere = 0;
}

int run_block(const CKBehaviorContext& c) {
    Node& node = *static_cast<Node*>(c.Behavior->GetAppData());
    return node.run->execute(node, *c.Behavior, false);
}

int run_swapped(const CKBehaviorContext& c) {
    Node& node = *static_cast<Node*>(c.Behavior->GetAppData());
    return node.run->execute(node, *c.Behavior, true);
}

#if defined(RECK2_LEAN) || defined(RECK2_OWN)
int run_kernel(const reck2::blocks::view::CKBehaviorContext& c) {
    Node& node = *static_cast<Node*>(c.Behavior->GetAppData());
    return node.run->execute(node, *c.Behavior, false);
}

// run_block's, under the name and the row of a kind of block that a body calls
// by its kernel.
const reck2::blocks::Kernel RunKernel{CKGUID(0x1f0b52bf, 0x4c3342dd), 0x00020000, "StreamingEventV1", run_block, run_kernel,
                                      "Logics/Behaviors/StreamingEvent.cpp"};
#endif

CKERROR run_callback(const CKBehaviorContext& c) {
    auto& node = *static_cast<Node*>(c.CallbackArg);
    node.run->callback(node, c.CallbackMessage);
    return CKBR_OK;
}

CKERROR on_ui(CKUICallbackStruct& what, void* data) {
    if (what.Reason == CKUIM_OUTTOCONSOLE) static_cast<Run*>(data)->console();
    return CK_OK;
}

// "name=value" among the words, or the default.
std::string option(const Words& w, const std::string& name, const std::string& otherwise) {
    for (const std::string& word : w)
        if (word.compare(0, name.size() + 1, name + "=") == 0) return word.substr(name.size() + 1);
    return otherwise;
}

bool has(const Words& w, const char* word) { return std::find(w.begin(), w.end(), word) != w.end(); }

Node& Run::node(const std::string& name) {
    for (auto& n : nodes_)
        if (n->name == name) return *n;
    fail(case_.name + ": no block " + name);
}

Link& Run::link(const std::string& name) {
    for (auto& l : links_)
        if (l->name == name) return *l;
    fail(case_.name + ": no link " + name);
}

CKBeObject& Run::owner(const std::string& name) {
    CKBeObject*& object = owners_[name];
    if (!object) {
        object = static_cast<CKBeObject*>(ck_.CreateObject(CKCID_GROUP, text(name)));
        if (!object) fail("no owner");
        level_->AddObject(object);
    }
    return *object;
}

// NAME.inN or NAME.outN
CKBehaviorIO* Run::port(const std::string& name) {
    const auto dot = name.find('.');
    CKBehavior* behavior = node(name.substr(0, dot)).behavior;
    const std::string p = name.substr(dot + 1);
    CKBehaviorIO* io = p.compare(0, 2, "in") == 0 ? behavior->GetInput(std::stoi(p.substr(2)))
                                                  : behavior->GetOutput(std::stoi(p.substr(3)));
    if (!io) fail(case_.name + ": no port " + name);
    return io;
}

// script NAME [owner=O] [prio=N] [idle]
// graph NAME PARENT [prio=N] [ins=N] [outs=N]
// block NAME PARENT [prio=N] [ins=N] [outs=N] [keep] [callbacks] | ACTIONS [| ACTIONS WHEN SWAPPED]
void Run::add_block(const Words& w) {
    const bool script = w[0] == "script", graph = script || w[0] == "graph";
    nodes_.push_back(std::make_unique<Node>());
    Node& n = *nodes_.back();
    n.name = w.at(1);
    n.run = this;
    n.parent = script ? "" : w.at(2);
    n.keeps_inputs = has(w, "keep");
    if (const auto it = case_.actions.find(n.name); it != case_.actions.end()) n.actions = it->second;
    if (const auto it = case_.swapped.find(n.name); it != case_.swapped.end()) n.swapped = it->second;

    n.behavior = static_cast<CKBehavior*>(ck_.CreateObject(CKCID_BEHAVIOR, text(n.name)));
    if (!n.behavior) fail("no behavior");
    CKBehavior& b = *n.behavior;
    n.id = b.GetID();
    b.SetAppData(&n);
    if (script) b.SetType(CKBEHAVIORTYPE_SCRIPT);
    if (graph) {
        b.UseGraph();
    } else {
        b.UseFunction();
        if (has(w, "callbacks")) {
            CKBehaviorPrototype* proto = CreateCKBehaviorPrototypeRunTime(text(n.name));
            proto->SetGuid(CKGUID(0x52654B32, 0x54657374));
            proto->SetApplyToClassID(CKCID_BEOBJECT);
            proto->SetFunction(run_block);
            proto->SetBehaviorCallbackFct(run_callback, CKDWORD(CKCB_BEHAVIORALL), &n);
            edited(b.InitFromPrototype(proto));
        } else {
            b.SetFunction(run_block);
#if defined(RECK2_LEAN) || defined(RECK2_OWN)
            // Not one that does what the views have no word for: executes others, or resets itself.
            if (kernels_ && std::none_of(n.actions.begin(), n.actions.end(), [&n](const Action& a) {
                    return a.words[0] == "exec" || a.words == Words{"activate", n.name, "reset"};
                })) {
                b.SetPrototypeGuid(RunKernel.guid);
                b.SetVersion(RunKernel.version);
            }
#endif
        }
    }
    const int ins = std::stoi(option(w, "ins", "1")), outs = std::stoi(option(w, "outs", "1"));
    for (int i = 0; i < ins; ++i) b.CreateInput(text("in" + std::to_string(i)));
    for (int i = 0; i < outs; ++i) b.CreateOutput(text("out" + std::to_string(i)));
    b.SetPriority(std::stoi(option(w, "prio", "0")));
    if (script) {
        CKBeObject& o = owner(option(w, "owner", "O"));
        edited(o.AddScript(&b));
        if (has(w, "idle")) level_->GetLevelScene()->SetObjectFlags(&b, CK_SCENEOBJECT_START_DEACTIVATE);
    } else if (n.parent != "-") {
        edited(node(n.parent).behavior->AddSubBehavior(&b));
    }
}

void Run::connect(Link& l) {
    edited(l.link->SetInBehaviorIO(l.from));
    edited(l.link->SetOutBehaviorIO(l.to));
    edited(l.graph->AddSubBehaviorLink(l.link));
}

// link NAME FROM[.N]>TO[.N] DELAY [off] [in=GRAPH]
// A graph's own port is an input at the start of a link and an output at its
// end; "off" links are made but not connected until "addlink". "in" names the
// graph of the link when TO is in no graph yet.
void Run::add_link(const Words& w) {
    const auto arrow = w.at(2).find('>');
    const auto name_and_number = [](const std::string& s) {
        const auto dot = s.find('.');
        return std::pair(s.substr(0, dot), dot == std::string::npos ? "0" : s.substr(dot + 1));
    };
    const auto [from, from_n] = name_and_number(w[2].substr(0, arrow));
    const auto [to, to_n] = name_and_number(w[2].substr(arrow + 1));
    links_.push_back(std::make_unique<Link>());
    Link& l = *links_.back();
    l.name = w.at(1);
    l.link = static_cast<CKBehaviorLink*>(ck_.CreateObject(CKCID_BEHAVIORLINK, text(l.name)));
    if (!l.link) fail("no link");
    l.id = l.link->GetID();
    const bool enters = node(to).parent == from || option(w, "in", "") == from;
    const bool leaves = node(from).parent == to;
    l.graph = node(option(w, "in", enters ? from : leaves ? to : node(from).parent)).behavior;
    l.from = port(from + (enters ? ".in" : ".out") + from_n);
    l.to = port(to + (leaves ? ".out" : ".in") + to_n);
    l.link->SetInitialActivationDelay(std::stoi(w.at(3)));
    l.link->SetActivationDelay(std::stoi(w.at(3)));
    if (!has(w, "off")) connect(l);
}

void Run::build() {
    level_ = static_cast<CKLevel*>(ck_.CreateObject(CKCID_LEVEL, text("level")));
    if (!level_) fail("no level");
    ck_.SetCurrentLevel(level_);
    for (const Words& w : case_.lines) {
        if (w[0] == "script" || w[0] == "graph" || w[0] == "block") add_block(w);
        else if (w[0] == "link") add_link(w);
        else if (w[0] == "limit") ck_.GetBehaviorManager()->SetBehaviorMaxIteration(std::stoi(w.at(1)));
        else fail(case_.name + ": unknown line " + w[0]);
    }
    edited(ck_.Play());
}

template <class Block>
int Run::execute(Node& n, Block& b, bool swapped) {
    ++n.calls;
    log_ += " " + n.name + (swapped ? "'[" : "[");
    for (int i = 0; i < b.GetInputCount(); ++i) {
        if (!b.IsInputActive(i)) continue;
        log_ += std::to_string(i);
        if (!n.keeps_inputs) b.ActivateInput(i, FALSE);
    }
    log_ += "]";
    bool again = false;
    for (const Action& a : swapped ? n.swapped : n.actions)
        if (a.call == 0 || a.call == n.calls) {
            if (a.words[0] == "out") b.ActivateOutput(std::stoi(a.words.at(1)), TRUE);
            else if (a.words[0] == "take") b.ActivateInput(std::stoi(a.words.at(1)), FALSE);
            else act(&n, a.words, again);
        }
    return again ? CKBR_ACTIVATENEXTFRAME : CKBR_OK;
}

// One action of a block (self) or of the host between two frames (self null).
void Run::act(Node* self, const Words& w, bool& again) {
    const std::string& verb = w[0];
    const auto arg = [&](size_t i) -> const std::string& {
        if (i >= w.size()) fail(case_.name + ": " + verb + " lacks an argument");
        return w[i];
    };
    const auto number = [&](size_t i) { return std::stoi(arg(i)); };
    const auto beh = [&](size_t i) { return node(arg(i)).behavior; };
    CKScene* scene = level_->GetLevelScene();
    CKMessageManager* messages = ck_.GetMessageManager();
    const CKBOOL reset = w.size() > 2 && w[2] == "reset";

    // The block itself
    if (verb == "again") again = true;
    else if (verb == "wait") edited(messages->RegisterWait(text(arg(1)), self->behavior, number(2), self->behavior->GetOwner()));
    else if (verb == "crash") crash();
    // Ports, activation, execution
    else if (verb == "on") port(arg(1))->Activate(TRUE);
    else if (verb == "off") port(arg(1))->Activate(FALSE);
    else if (verb == "activate") beh(1)->Activate(TRUE, reset);
    else if (verb == "deactivate") beh(1)->Activate(FALSE, reset);
    else if (verb == "start") scene->Activate(beh(1), reset);
    else if (verb == "stop") scene->DeActivate(beh(1));
    else if (verb == "startobject") scene->Activate(&owner(arg(1)), reset);
    else if (verb == "stopobject") scene->DeActivate(&owner(arg(1)));
    else if (verb == "exec") {
        log_ += " " + arg(1) + "{";
        const int result = beh(1)->Execute(0.0f);
        log_ += " }" + std::to_string(result);
    }
    else if (verb == "send") messages->SendMessageSingle(messages->AddMessageType(text(arg(1))), &owner(arg(2)));
    // The graph and the scripts of an object
    else if (verb == "addscript") edited(owner(arg(2)).AddScript(beh(1)));
    else if (verb == "removescript") edited(owner(arg(2)).RemoveScript(node(arg(1)).id) ? CK_OK : CKERR_NOTFOUND);
    else if (verb == "add") edited(beh(2)->AddSubBehavior(beh(1)));
    else if (verb == "remove") edited(beh(1)->GetParent()->RemoveSubBehavior(beh(1)) ? CK_OK : CKERR_NOTFOUND);
    else if (verb == "addlink") connect(link(arg(1)));
    else if (verb == "unlink") edited(link(arg(1)).graph->RemoveSubBehaviorLink(link(arg(1)).link) ? CK_OK : CKERR_NOTFOUND);
    else if (verb == "destroy") edited(ck_.DestroyObject(node(arg(1)).behavior));
    else if (verb == "destroylink") edited(ck_.DestroyObject(link(arg(1)).link));
    else if (verb == "from") edited(link(arg(1)).link->SetInBehaviorIO(port(arg(2))));
    else if (verb == "to") edited(link(arg(1)).link->SetOutBehaviorIO(port(arg(2))));
    else if (verb == "delay") link(arg(1)).link->SetActivationDelay(number(2));
    else if (verb == "initial") link(arg(1)).link->SetInitialActivationDelay(number(2));
    else if (verb == "prio") beh(1)->SetPriority(number(2));
    else if (verb == "swap") beh(1)->SetFunction(run_swapped);
    else if (verb == "unswap") beh(1)->SetFunction(run_block);
    else if (verb == "nofunction") beh(1)->SetFunction(nullptr);
    else if (verb == "limit") ck_.GetBehaviorManager()->SetBehaviorMaxIteration(number(1));
    else if (verb == "restore") {  // a state in which the block is active, or not: only Restored tells of it
#ifdef RECK2_LEAN
        if (CKScriptListener* listener = ck_.GetScriptListener()) listener->Restored();
#endif
#ifdef RECK2_OWN  // they have one way in
        const bool on = arg(2) == "on";
        beh(1)->ModifyFlags(on ? CKBEHAVIOR_ACTIVE : 0, on ? 0 : CKBEHAVIOR_ACTIVE);
#else
        CKDWORD& flags = BehaviorFlags::of(*beh(1));
        flags = arg(2) == "on" ? flags | CKBEHAVIOR_ACTIVE : flags & ~CKDWORD(CKBEHAVIOR_ACTIVE);
#endif
    }
    else if (verb == "reuse") {  // what was just destroyed is somebody else's memory by now
        for (const std::size_t size : {sizeof(CKBehavior), sizeof(CKBehaviorIO)})
            for (int i = 0; i < 256; ++i) reused_.emplace_back(size, char(0xEE));
    }
    else fail(case_.name + ": unknown action " + verb);
}

void Run::print_log(const char* title) {
    if (!log_.empty()) out_ << "  " << title << log_ << "\n";
    log_.clear();
}

void Run::print_state() {
    std::string ports, scene;
    out_ << "  flags";
    for (auto& n : nodes_) {
        if (!alive(*n, n->behavior)) continue;
        CKBehavior& b = *n->behavior;
        const auto flags = CKDWORD(b.GetFlags());
        out_ << " " << n->name << "=";
        for (const auto& [bit, letter] : BehaviorLetters)
            if (flags & bit) out_ << letter;
        for (int i = 0; i < b.GetInputCount(); ++i)
            if (b.IsInputActive(i)) ports += " " + n->name + ".in" + std::to_string(i);
        for (int i = 0; i < b.GetOutputCount(); ++i)
            if (b.IsOutputActive(i)) ports += " " + n->name + ".out" + std::to_string(i);
        if (n->parent.empty() && b.IsActiveInCurrentScene()) scene += " " + n->name;
    }
    out_ << "\n";
    if (!ports.empty()) out_ << "  on" << ports << "\n";
    if (!links_.empty()) out_ << "  links";
    for (auto& l : links_) {
        if (!alive(*l, l->link)) continue;
        const CKDWORD flags = link_flags(*l->link);
        out_ << " " << l->name << "=" << l->link->GetActivationDelay() << "/"
                  << l->link->GetInitialActivationDelay() << (flags & 1 ? "d" : "") << (flags & 2 ? "t" : "");
    }
    if (!links_.empty()) out_ << "\n";
    CKBehaviorManager& manager = *ck_.GetBehaviorManager();
    out_ << "  manager";
    for (int i = 0; i < manager.GetObjectsCount(); ++i) out_ << " " << manager.GetObject(i)->GetName();
    out_ << "\n  scene" << scene << std::endl;
}

void Run::begin() {
    out_ << "case " << case_.name << std::endl;
    ck_.SetInterfaceMode(FALSE, on_ui, this);
    build();
    print_log("build");
}

void Run::frame(int frame) {
    out_ << " frame " << frame << std::endl;
    if (const auto it = case_.before.find(frame); it != case_.before.end()) {
        bool ignored = false;
        for (const Action& a : it->second) act(nullptr, a.words, ignored);
    }
    print_log("host");
    ck_.Process();
    print_log("run");
    print_state();
}

#ifdef RECK2_LEAN
// The one listener of a context passes everything on, to the links first.
class Listeners final : public CKScriptListener {
public:
    void add(CKScriptListener& one) { all_.push_back(&one); }
    void Prepare() override { for (auto* l : all_) l->Prepare(); }
    void Edited(CKObject* what) override { for (auto* l : all_) l->Edited(what); }
    void Relocated(CKParameter* what) override { for (auto* l : all_) l->Relocated(what); }
    void Deleted(CKObject* what) override { for (auto* l : all_) l->Deleted(what); }
    void Read() override { for (auto* l : all_) l->Read(); }
    void Restored() override { for (auto* l : all_) l->Restored(); }

private:
    std::vector<CKScriptListener*> all_;
};
#endif

struct Options {
    bool lean = false, kernels = false, check = false, leave = false;
#ifdef RECK2_OWN
    std::string modules, prints;
    bool stitch = false;
#endif
};

// A context of its own, with a case in it.
class World {
public:
    // `waits`: prints when it ends, not on the way.
    World(const Case& table, bool waits, const Options& options) {
        if (CKCreateContext(&context_, nullptr, 0, 0) != CK_OK || !context_) fail("CKCreateContext failed");
#ifdef RECK2_LEAN
        if (options.kernels) {
            links_ = std::make_unique<reck2::blocks::Links>(*context_, std::vector{RunKernel}, options.check);
            listeners_.add(*links_);
        }
        if (options.lean) {
            lean_ = std::make_unique<reck2::lean::CkDriver>(
                *context_, [](CKBehavior& b) { return b.GetFunction() == run_block ? RunKernel.name : nullptr; });
            lean_->driver().set_check(options.check);
            lean_->driver().set_leave_every(options.leave ? 3 : 0);
            listeners_.add(*lean_);
        }
        if (options.kernels || options.lean) context_->SetScriptListener(&listeners_);
#elif defined(RECK2_OWN)
        runner_ = reck2::blocks::make_runner(*context_, {RunKernel}, options.kernels);
        runner_->driver().set_check(options.check);
        runner_->driver().set_leave_every(options.leave ? 3 : 0);
        runner_->force_leave_every(options.leave ? 3 : 0);
        if (!options.modules.empty() || !options.prints.empty() || options.stitch) {
            using Fallback = reck2::blocks::Shelf::Fallback;
            shelf_ = std::make_unique<reck2::blocks::Shelf>(*runner_, "ck-graphs", options.stitch ? Fallback::Stitch : Fallback::Interpret);
            if (!options.modules.empty()) shelf_->add(options.modules);
            if (!options.prints.empty()) shelf_->print_to(options.prints);
        }
#else
        if (options.lean || options.kernels) fail("built without lean code");
#endif
        run_ = std::make_unique<Run>(*context_, table, options.kernels, waits ? later_ : std::cout);
        run_->begin();
    }
    ~World() {
        run_->end();
        std::cout << later_.str() << std::flush;
#ifdef RECK2_LEAN
        interpreted += context_->GetInterpretedGraphs();
        if (lean_) {
            if (context_->ProcessDebugStart() == CK_OK) fail("single stepping would walk the graphs");
            executed += lean_->driver().executes();
            generic += lean_->driver().generic().executes();
            stops += lean_->driver().counts().stops;
            disagreements += lean_->driver().counts().disagreements;
            kernels += lean_->driver().calls().kernels;
            without += lean_->driver().calls().without;
        }
        context_->SetScriptListener(nullptr);
        lean_.reset();
        if (links_) differences += links_->counts().differences;
        links_.reset();
#elif defined(RECK2_OWN)
        const auto& driver = runner_->driver();
        executed += driver.executes();
        generic += driver.generic().executes();
        stops += driver.counts().stops;
        disagreements += driver.counts().disagreements;
        kernels += driver.calls().kernels;
        without += driver.calls().without;
        for (const auto& library : shelf_ ? shelf_->libraries() : std::vector<reck2::blocks::Shelf::Library>())
            if (!library.refused.empty()) fail((library.file + ": " + library.refused).c_str());
        for (const auto& missing : shelf_ ? shelf_->missing() : std::vector<reck2::blocks::Shelf::Missing>())
            if (!missing.not_stitched.empty()) fail(missing.not_stitched.c_str());
        for (const auto& [name, runs] : runner_->ran())
            for (const reck2::lean::Ran& ran : {runs.first, runs.edited}) {
                printed += ran.by[static_cast<std::size_t>(reck2::lean::Way::Native)];
                left += ran.left;
            }
        runner_.reset();
#endif
        CKCloseContext(context_);
    }
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    Run& run() { return *run_; }

    static inline unsigned long long executed = 0, generic = 0, interpreted = 0, stops = 0, disagreements = 0;
    static inline unsigned long long kernels = 0, without = 0, differences = 0;
    static inline unsigned long long printed = 0, left = 0;  // executions of scripts by their printed code

private:
    CKContext* context_ = nullptr;
    std::ostringstream later_;
#ifdef RECK2_LEAN
    Listeners listeners_;
    std::unique_ptr<reck2::blocks::Links> links_;
    std::unique_ptr<reck2::lean::CkDriver> lean_;
#elif defined(RECK2_OWN)
    std::unique_ptr<reck2::blocks::GraphRunner> runner_;
    std::unique_ptr<reck2::blocks::Shelf> shelf_;
#endif
    std::unique_ptr<Run> run_;
};

}  // namespace

int main(int argc, char** argv) {
    Words names, options;
    std::string modules, prints;
    for (int i = 1; i < argc; ++i)
        if (const std::string word = argv[i]; i + 1 < argc && word == "--modules") modules = argv[++i];
        else if (i + 1 < argc && word == "--print-modules") prints = argv[++i];
        else (word[0] == '-' ? options : names).push_back(word);
    if (names.empty())
        fail("usage: ck_graphs TABLE [CASE] [--pair] [--lean] [--kernels] [--check] [--leave] [--stitch] [--modules DIR] [--print-modules DIR]");
    if (CKStartUp() != CK_OK) fail("CKStartUp failed");
#ifdef RECK2_OWN
    options.push_back("--lean");
#endif
    Options o{has(options, "--lean"), has(options, "--kernels"), has(options, "--check"), has(options, "--leave")};
    const bool stitch = has(options, "--stitch");
    if ((o.check && !o.lean) || (o.leave && !o.check && modules.empty() && !stitch)) fail("--check is of --lean, --leave of --check, --stitch or --modules");
    if (!modules.empty() || !prints.empty() || stitch) {
#ifdef RECK2_OWN
        // This file's kernel goes by the row of a kind that has a site, and that is the kind's own source.
        if (o.kernels) fail("--kernels is not for printed code");
        o.modules = modules;
        o.prints = prints;
        o.stitch = stitch;
#else
        fail("built without printed code");
#endif
    }
    std::vector<Case> cases = read_table(names[0].c_str());
    if (names.size() > 1) std::erase_if(cases, [&](const Case& c) { return c.name != names[1]; });
    const std::size_t at_once = has(options, "--pair") ? 2 : 1;
    for (std::size_t i = 0; i < cases.size(); i += at_once) {
        std::vector<std::unique_ptr<World>> worlds;
        for (std::size_t k = i; k < cases.size() && k < i + at_once; ++k)
            worlds.push_back(std::make_unique<World>(cases[k], k > i, o));
        bool more = true;
        for (int frame = 1; more; ++frame) {
            more = false;
            for (auto& w : worlds) {
                if (frame > w->run().frames()) continue;
                w->run().frame(frame);
                more = true;
            }
        }
        for (auto& w : worlds) w.reset();  // in order: each prints now
    }
    CKShutdown();
    if (cases.empty()) fail("no such case");
    std::cerr << "graph executions: " << World::executed << " on lean code (" << World::generic
              << " not wholly in a body), " << World::interpreted
              << " in CK2's interpreter; " << World::stops << " went on in new code, " << World::disagreements
              << " disagreements" << std::endl;
    if (o.kernels)
        std::cerr << "kernels: " << World::kernels << " calls out of bodies, " << World::without
                  << " more were made through Execute for want of a link; " << World::differences
                  << " links unlike new ones" << std::endl;
    if (!modules.empty() || stitch)
        std::cerr << "modules: " << World::printed << " executions of scripts by printed code, " << World::left
                  << " of them left in the middle" << std::endl;
#ifdef RECK2_OWN  // a kernel is there or is not: no link comes and goes
    const bool idle = o.kernels && names.size() == 1 && World::kernels == 0;
#else
    const bool idle = o.lean && o.kernels && names.size() == 1 && (World::kernels == 0 || World::without == 0);
#endif
    return World::disagreements != 0 || World::differences != 0 || idle || (o.lean && World::interpreted != 0);
}
