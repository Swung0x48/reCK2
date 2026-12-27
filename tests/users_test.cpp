#include "reck2/lean/users.hpp"

#include <algorithm>
#include <map>
#include <random>
#include <vector>

#include "test.hpp"

int main() {
    reck2::test::Suite suite;

    suite.run("users: the same answers in the same order as lists of them, added and removed at random", [](reck2::test::Suite& t) {
        reck2::lean::Users<std::uint32_t, int> users;
        std::map<std::uint32_t, std::vector<int*>> lists;
        std::vector<int> user(40);
        std::mt19937 random(1);
        RECK2_CHECK(t, users.find(3) == nullptr);
        users.remove(3, &user[0]);
        for (int n = 0; n < 60000; ++n) {
            const auto used = static_cast<std::uint32_t>(random() % 700);
            int* const who = &user[random() % user.size()];
            std::vector<int*>& list = lists[used];
            const auto at = std::ranges::find(list, who);
            if (at == list.end() && random() % 3 != 0) {
                users.add(used, who);
                list.push_back(who);
            } else {
                users.remove(used, who);
                if (at != list.end())
                    list.erase(at);
            }
            std::vector<int*> got;
            users.each(used, [&](int& u) { got.push_back(&u); });
            RECK2_CHECK(t, got == list);
            RECK2_CHECK(t, users.find(used) == (list.empty() ? nullptr : list.front()));
        }
    });

    return suite.finish();
}
