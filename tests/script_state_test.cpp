// The scripts' state as bytes (own/script_state.hpp): what a value names is found again where it has another number, and
// what does not fit is refused before anything is written.

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "reck2/own/game_folder.hpp"
#include "reck2/own/script_state.hpp"
#include "reck2/program/edit.hpp"
#include "test.hpp"

using namespace reck2::own;
using namespace reck2::program;

namespace {

constexpr Guid Message{1, 1};
constexpr Guid Text{2, 2};
constexpr Guid Plain{3, 3};

// Messages by a table, objects by their place in the order of all.
struct Messages final : World {
    std::vector<std::string> known;
    std::vector<std::uint32_t> objects;
    GameFolder folder;

    std::string written(const std::string& text) override { return folder.written(text); }
    std::string here(const std::string& text) override { return folder.here(text); }

    Named::What what(Guid type) override {
        return type == Message ? Named::What::Message : type == Text ? Named::What::Text : Named::What::Number;
    }
    Named name(Named::What what, std::uint32_t number) override {
        if (what == Named::What::Message && number < known.size())
            return {what, 0, known[number], 0};
        if (what == Named::What::Object)
            return {what, 1, {}, static_cast<std::uint32_t>(std::ranges::find(objects, number) - objects.begin())};
        return {Named::What::Number, 0, {}, number};
    }
    std::optional<std::uint32_t> number(const Named& name) override {
        if (name.what == Named::What::Object)
            return name.number < objects.size() ? std::optional(objects[name.number]) : std::nullopt;
        const auto it = std::ranges::find(known, name.name.value_or(""));
        return it != known.end() ? std::optional(static_cast<std::uint32_t>(it - known.begin())) : std::nullopt;
    }
};

// A graph with a link that waits, three values, and a value outside of it.
struct Example {
    Scripts s;
    Messages world;
    BehaviorId root, child;
    LinkId link;
    ParamId message, unknown, text, loose;

    explicit Example(std::vector<std::string> messages, std::uint32_t first_object) {
        world.known = std::move(messages);
        Module& m = s.module;
        root = m.add_graph({}, "Root");
        const IoId in = m.add_input(root, "In");
        child = m.add_block(root, m.add_prototype({7, 7}, 1), "Block");
        link = m.add_link(root, in, m.add_input(child, "In"), 3);
        m.add_input_param(child, Plain, "A");
        message = m.add_local_param(root, Message, "message");
        unknown = m.add_local_param(root, Message, "no message");
        text = m.add_local_param(root, Text, "text");
        loose = m.new_param(ParamClass::Out, Plain, "cell");
        s.nodes.level(m);
        for (std::uint32_t i = 0; i < m.entry_count(); ++i)
            if (const Ref e = m.entry(i); m.kind(e) != Kind::Prototype) {
                set_object_id(m, e, first_object + i);
                world.objects.push_back(first_object + i);
            }
        for (const ParamId p : {message, unknown, loose}) {
            s.nodes.settle(p, ValueKind::Fixed);
            s.nodes.resize(p, 4);
        }
    }
    void set(ParamId p, std::uint32_t value) { std::memcpy(s.nodes.value(p)->data.get(), &value, sizeof value); }
    std::uint32_t get(ParamId p) const {
        std::uint32_t value = 0;
        std::memcpy(&value, s.nodes.value(p)->data.get(), sizeof value);
        return value;
    }
    std::vector<std::uint8_t> write() {
        StateWriter out(world);
        write_state(out, s);
        return out.finish("sound");
    }
    std::string read(std::span<const std::uint8_t> bytes, Pass pass, const std::string& needs = "sound") {
        StateReader in(world, needs, bytes);
        read_state(in, s, StateOutline(s), pass);
        return in.why();
    }
};

Example running() {
    Example a({"Start", "Stop", "Again"}, 10);
    a.s.nodes.find(a.child)->add_flags(behavior_flags::Active);
    a.s.nodes.find(a.root)->add_flags(behavior_flags::Active | behavior_flags::ActivateNextFrame);
    *a.s.nodes.countdown(a.link) = {-2, 1};
    a.set(a.message, 1);
    a.set(a.unknown, 99);
    a.set(a.loose, 5);
    a.s.nodes.assign(a.text, std::to_array<std::uint8_t>({'y', 'e', 's', 0, 77}));
    return a;
}

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("State goes to scripts whose objects and messages have other numbers", [](reck2::test::Suite& t) {
        Example a = running();
        Example b({"Again", "New", "Start", "Stop"}, 500);
        const std::vector<std::uint8_t> bytes = a.write();
        RECK2_CHECK(t, b.read(bytes, Pass::Check).empty() && b.get(b.loose) == 0);
        RECK2_CHECK(t, b.read(bytes, Pass::Write).empty());
        RECK2_CHECK(t, b.s.nodes.find(b.child)->flags() == behavior_flags::Active);
        RECK2_CHECK(t, b.s.nodes.find(b.root)->flags() == (behavior_flags::Active | behavior_flags::ActivateNextFrame));
        RECK2_CHECK(t, b.s.nodes.countdown(b.link)->left == -2 && b.s.nodes.countdown(b.link)->waiting == 1);
        RECK2_CHECK(t, b.get(b.message) == 3 && b.get(b.unknown) == 99 && b.get(b.loose) == 5);
        const std::span<const std::uint8_t> text = b.s.nodes.value(b.text)->bytes();
        RECK2_CHECK(t, text.size() == 5 && text[0] == 'y' && text[3] == 0 && text[4] == 0);
        RECK2_CHECK(t, b.write() == bytes);
    });

    suite.run("What does not fit is refused with the reason", [](reck2::test::Suite& t) {
        Example a = running();
        const std::vector<std::uint8_t> bytes = a.write();
        const auto why = [&](Example& b, const char* part, const std::string& needs = "sound") {
            return b.read(bytes, Pass::Check, needs).find(part) != std::string::npos;
        };
        Example same({"Start", "Stop", "Again"}, 10);
        RECK2_CHECK(t, why(same, "needs 'sound'; this one needs ''", ""));
        RECK2_CHECK(t, !same.read(std::span(bytes).first(bytes.size() - 4), Pass::Check).empty());
        Example fewer({"Start"}, 10);
        RECK2_CHECK(t, why(fewer, "'Stop'"));
        same.s.module.behavior_mut(same.child)->priority = 1;
        RECK2_CHECK(t, why(same, "(Root) has another structure"));
        Example address({"Start", "Stop", "Again"}, 10);
        address.s.nodes.settle(address.message, ValueKind::Address);
        RECK2_CHECK(t, why(address, "(message)"));
    });

    suite.run("The values alone, for what is made from them before the check", [](reck2::test::Suite& t) {
        Example a = running(), b({"Again", "New", "Start", "Stop"}, 500);
        for (Example* const e : {&a, &b}) {
            e->s.nodes.settle(e->unknown, ValueKind::Address);
            e->s.nodes.resize(e->unknown, sizeof(void*));
        }
        a.set(a.unknown, 1);  // in b nobody has made this one yet
        const std::vector<std::uint8_t> bytes = a.write();
        RECK2_CHECK(t, b.read(bytes, Pass::Values).empty());
        RECK2_CHECK(t, b.get(b.message) == 3 && b.get(b.loose) == 5 && b.s.nodes.value(b.text)->bytes().size() == 5);
        RECK2_CHECK(t, !b.read(bytes, Pass::Check).empty());
    });

    suite.run("A text in the game's folder is in the folder of the game that reads it", [](reck2::test::Suite& t) {
        const GameFolder there("C:\\Ballance"), here("/home/games/ballance"), nowhere;
        RECK2_CHECK(t, there.written("C:\\Ballance\\Database.tdb") == "{game}\\Database.tdb");
        RECK2_CHECK(t, there.written("C:\\Ballance") == "{game}" && here.here("{game}\\") == "/home/games/ballance\\");
        RECK2_CHECK(t, there.written("C:\\Ballance2\\x") == "C:\\Ballance2\\x" && there.written("x C:\\Ballance") == "x C:\\Ballance");
        RECK2_CHECK(t, nowhere.written("/a") == "/a" && nowhere.here("{game}/a") == "{game}/a");

        Example a = running(), b = running();
        a.world.folder = there;
        b.world.folder = here;
        const std::string path = "C:\\Ballance\\3D Entities";
        std::vector<std::uint8_t> room(path.begin(), path.end());
        room.insert(room.end(), {0, 0, 9});  // more than the text needs; what stands there does not count
        a.s.nodes.assign(a.text, room);
        const std::vector<std::uint8_t> bytes = a.write();
        RECK2_CHECK(t, std::ranges::search(bytes, std::string_view("Ballance")).empty());
        RECK2_CHECK(t, b.read(bytes, Pass::Check).empty() && b.read(bytes, Pass::Write).empty());
        const std::span<const std::uint8_t> text = b.s.nodes.value(b.text)->bytes();
        const std::string wanted = "/home/games/ballance\\3D Entities";
        RECK2_CHECK(t, text.size() == wanted.size() + 3 && std::string(text.begin(), text.end()).c_str() == wanted);
        RECK2_CHECK(t, b.write() == bytes);
    });

    return suite.finish();
}
