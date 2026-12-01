#include <set>
#include <string>
#include <thread>
#include <vector>

#include "catch_amalgamated.hpp"
#include "hy/core/symbol.hpp"

using hy::Symbol;

TEST_CASE("Symbol: interning gives pointer equality", "[symbol]")
{
    const Symbol a = Symbol::intern("volt");
    const Symbol b = Symbol::intern(std::string("vo") + "lt");
    REQUIRE(a == b);
    REQUIRE(a.view() == "volt");
    REQUIRE(a.view().data() == b.view().data());
    REQUIRE(a != Symbol::intern("volts"));
}

TEST_CASE("Symbol: default is the empty symbol", "[symbol]")
{
    REQUIRE(Symbol().empty());
    REQUIRE(Symbol() == Symbol::intern(""));
    REQUIRE_FALSE(Symbol::intern("x").empty());
    REQUIRE(sizeof(Symbol) == 8);
}

TEST_CASE("Symbol: order is by UTF-8 bytes", "[symbol]")
{
    REQUIRE(Symbol::intern("a") < Symbol::intern("b"));
    REQUIRE(Symbol::intern("Z") < Symbol::intern("a")); // 'Z' 0x5a < 'a' 0x61
    REQUIRE(Symbol::intern("ab") < Symbol::intern("abc"));
    REQUIRE(Symbol::intern("z") <
            Symbol::intern("\xC3\xA9")); // "é" bytes start with 0xC3: unsigned compare
    REQUIRE(Symbol::intern("\xE2\x84\xA6") < Symbol::intern("\xF0\x9F\x98\x80"));
    std::set<Symbol> s{Symbol::intern("b"), Symbol::intern("a"), Symbol::intern("b")};
    REQUIRE(s.size() == 2);
    REQUIRE(s.begin()->view() == "a");
}

TEST_CASE("Symbol: concurrent interning yields one entry per string", "[symbol]")
{
    constexpr int kThreads = 8;
    constexpr int kNames = 200;
    std::vector<std::vector<Symbol>> got(kThreads);
    std::vector<std::thread> ts;
    for (int t = 0; t < kThreads; ++t) {
        ts.emplace_back([&, t] {
            for (int i = 0; i < kNames; ++i)
                got[t].push_back(Symbol::intern("conc" + std::to_string(i)));
        });
    }
    for (auto &t : ts)
        t.join();
    for (int t = 1; t < kThreads; ++t)
        REQUIRE(got[t] == got[0]);
}
