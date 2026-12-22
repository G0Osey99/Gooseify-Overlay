#pragma once
#include <set>
#include <string>

// Who is in your party, going by what chat says about it. Nothing is asked of the server: a party from before
// Gooseify was loaded is known once /party list is typed, or as its members talk. Pure, for the unit tests.
namespace goose::chat {

class PartyList {
public:
    // Each line of chat, without colour codes. self: your own name, which is left out.
    void OnLine(const std::string& line, const std::string& self);
    bool Has(const std::string& name) const { return names_.count(name) > 0; }
    size_t Size() const { return names_.size(); }

private:
    void Add(const std::string& names, const std::string& self);  // "[MVP+] Alice, Bob and [VIP] Carol"
    std::set<std::string> names_;
    std::string self_;
};

}  // namespace goose::chat
