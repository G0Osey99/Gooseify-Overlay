#pragma once
#include <string>

// Whether a setting matches what was typed in the menu's search. Nothing here draws, so the unit tests
// can run it.
namespace goose::ui::search {

// Every word typed has to be in the text, in any order. Case and British or American spelling don't
// matter, and common other names for things count ("transparency" finds opacity).
bool Matches(const std::string& query, const std::string& text);

}  // namespace goose::ui::search
