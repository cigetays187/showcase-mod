#pragma once
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

struct Input { long long tick; int button; bool down; bool p1; };

struct Macro {
    std::vector<Input> inputs;
    size_t next = 0;

    void clear() { inputs.clear(); next = 0; }
    void record(long long tick, int button, bool down, bool p1) {
        inputs.push_back({tick, button, down, p1});
    }
    // Checkpoint'e donunce: o andan sonraki girdileri sil, basili kalanlari birak
    void rewind(long long tick) {
        while (!inputs.empty() && inputs.back().tick >= tick) inputs.pop_back();
        std::map<std::pair<int, bool>, bool> held;
        for (auto const& i : inputs) held[{i.button, i.p1}] = i.down;
        for (auto const& [key, down] : held)
            if (down) record(tick, key.first, false, key.second);
        next = 0;
    }
    // Zamani gelen siradaki girdiyi verir
    bool pop(long long tick, Input& out) {
        if (next >= inputs.size() || inputs[next].tick > tick) return false;
        out = inputs[next++];
        return true;
    }
    std::string serialize() const {
        std::ostringstream s;
        for (auto const& i : inputs)
            s << i.tick << ' ' << i.button << ' ' << i.down << ' ' << i.p1 << '\n';
        return s.str();
    }
    void load(std::string const& text) {
        clear();
        std::istringstream s(text);
        Input i;
        while (s >> i.tick >> i.button >> i.down >> i.p1) inputs.push_back(i);
    }
};
