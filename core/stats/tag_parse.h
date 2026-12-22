#pragma once
#include <map>
#include <optional>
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

// All of these give nothing for a reply that isn't what the service documents: that's "couldn't check",
// not "no tags".
using ByUuid = std::map<std::string, std::vector<Tag>>;  // undashed, lower case
std::optional<ByUuid> UrchinTags(const json& reply);     // POST /v3/players; players without tags may be missing
// Urchin's monthly session is a diff of the player's Hypixel data. 1: found (out set), 0: not in
// the diff (unchanged), -1: present but unusable (the field appeared during the month).
int FindDelta(const json& node, const std::string& key, long long& out);
std::optional<ByUuid> XadiaTags(const json& reply);      // POST /v1/players
// One tag for each thing they're listed for. An entry about someone else (another uuid, dashed or not) doesn't count.
std::optional<std::vector<Tag>> WatcherTags(const json& reply, const std::string& uuid);
// Bordic's Cubelify reply. Ping and language tags are dropped; safelist and playtime-gap
// tags are kept as information, not warnings.
std::optional<std::vector<Tag>> BordicTags(const json& reply);

std::string Undash(std::string uuid);  // lower case too

}  // namespace goose::stats::parse
