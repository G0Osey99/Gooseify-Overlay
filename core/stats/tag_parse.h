#pragma once
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "stats/hypixel.h"

// Turning each blacklist service's reply into tags. Pure functions (no network), so the unit tests
// can feed them sample replies.
namespace goose::stats::parse {

using json = nlohmann::json;

const json* Field(const json& o, const char* key);  // null if o isn't an object or lacks key
std::string Str(const json& o, const char* key);    // "" unless it's a string

std::vector<Tag> UrchinTags(const json& reply);
// Urchin's monthly session is a diff of the player's Hypixel data. 1: found (out set), 0: not in
// the diff (unchanged), -1: present but unusable (the field appeared during the month).
int FindDelta(const json& node, const std::string& key, long long& out);
std::vector<Tag> XadiaTags(const json& reply);
// Only an entry for this player (uuid, dashed or not) counts: Watcher looks players up by name.
std::vector<Tag> WatcherTags(const json& reply, const std::string& uuid);
// Bordic's Cubelify "tags" array. Ping and language tags are dropped; safelist and playtime-gap
// tags are kept as information, not warnings.
std::vector<Tag> BordicTags(const json& tags);

}  // namespace goose::stats::parse
