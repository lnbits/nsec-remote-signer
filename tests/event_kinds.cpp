#include "event_kinds.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <map>
#include <string>

int main() {
    // Golden labels supplied by the user, including every member of each range.
    std::ifstream fixture("tests/fixtures/event_kinds.tsv");
    assert(fixture);
    std::map<unsigned, std::string> expected{{2, "Recommend Relay"}};
    std::string line;
    while (std::getline(fixture, line)) {
        auto tab = line.find('\t'), dash = line.find('-');
        assert(tab != std::string::npos);
        unsigned first = std::stoul(line.substr(0, tab));
        unsigned last = dash < tab ? std::stoul(line.substr(dash + 1, tab - dash - 1)) : first;
        for (unsigned kind = first; kind <= last; ++kind) {
            assert(!expected.count(kind));
            expected[kind] = line.substr(tab + 1);
        }
    }
    // Also cover every unlisted kind and every range boundary in the valid domain.
    for (unsigned kind = 0; kind <= 65535; ++kind) {
        auto value = std::to_string(kind);
        auto it = expected.find(kind);
        assert(UI::getReadableEventKind(value) == (it == expected.end() ? "Kind " + value : it->second));
    }
    for (const auto& value : {"", "-1", "01", " 1", "1 ", "1abc", "65536", "9999999999999999999999999999"})
        assert(UI::getReadableEventKind(value) == std::string("Kind ") + value);
    std::cout << "PASS: all " << expected.size() << " named kinds, all 65536 kind values, ranges and invalid-input fallback\n";
}
