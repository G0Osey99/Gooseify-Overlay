#include "stats/tag_parse.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>

#include "util/text.h"

namespace goose::stats::parse {

namespace {
// "blatant_cheater" -> "BC"
std::string Initials(const std::string& type) {
    std::string out;
    bool start = true;
    for (char c : type) {
        if (c == '_' || c == ' ' || c == '-') {
            start = true;
        } else if (start) {
            out += (char)toupper((unsigned char)c);
            start = false;
        }
    }
    return out.empty() ? "?" : out;
}

// "blatant_cheater" -> "Blatant cheater"
std::string Label(const std::string& type) {
    std::string out = type;
    for (char& c : out)
        if (c == '_') c = ' ';
    if (!out.empty()) out[0] = (char)toupper((unsigned char)out[0]);
    return out;
}

unsigned ColorFor(const std::string& type) {
    if (type.find("cheat") != std::string::npos || type.find("hack") != std::string::npos ||
        type.find("blatant") != std::string::npos || type.find("closet") != std::string::npos)
        return 0xFF5555;
    if (type.find("snip") != std::string::npos) return 0xFFAA00;
    if (type.find("caution") != std::string::npos || type.find("risk") != std::string::npos) return 0xFFFF55;
    return 0xAAAAAA;
}

unsigned ParseHex(const std::string& s, unsigned fallback) {
    if (s.size() != 7 || s[0] != '#') return fallback;
    char* end = nullptr;
    unsigned long v = strtoul(s.c_str() + 1, &end, 16);
    return end && *end == 0 ? (unsigned)v : fallback;
}

}  // namespace

std::string Undash(std::string u) {
    std::erase(u, '-');
    for (char& c : u) c = (char)tolower((unsigned char)c);
    return u;
}

const json* Field(const json& o, const char* key) {
    if (!o.is_object()) return nullptr;
    auto it = o.find(key);
    return it == o.end() ? nullptr : &*it;
}

std::string Str(const json& o, const char* key) {
    const json* v = Field(o, key);
    return v && v->is_string() ? v->get<std::string>() : std::string();
}

int FindDelta(const json& node, const std::string& key, long long& out) {
    if (!node.is_object()) return 0;
    for (auto it = node.begin(); it != node.end(); ++it) {
        if (it.key() == key) {
            const json& v = it.value();
            if (v.is_number()) {
                out = v.get<long long>();
                return 1;
            }
            const json* o = Field(v, "old");
            const json* n = Field(v, "new");
            if (o && n && o->is_number() && n->is_number()) {
                out = n->get<long long>() - o->get<long long>();
                return 1;
            }
            return -1;
        }
        if (int r = FindDelta(it.value(), key, out)) return r;
    }
    return 0;
}

std::optional<ByUuid> UrchinTags(const json& reply) {
    const json* players = Field(reply, "players");
    if (!players || !players->is_object()) return std::nullopt;
    ByUuid out;
    for (const auto& [uuid, list] : players->items()) {
        if (!list.is_array()) return std::nullopt;
        std::vector<Tag>& tags = out[Undash(uuid)];
        for (const auto& t : list) {
            const std::string type = Str(t, "tag_type");
            if (type.empty()) continue;
            Tag tag;
            tag.source = "Urchin";
            tag.shortText = type == "confirmed_cheater" ? "CH" : Initials(type);  // CC is a closet cheater
            tag.label = Label(type);
            tag.reason = Str(t, "reason");
            tag.color = ColorFor(type);
            tag.info = type == "replays_needed" || type == "info";  // asks for evidence: not an accusation
            tags.push_back(std::move(tag));
        }
    }
    return out;
}

std::optional<ByUuid> XadiaTags(const json& reply) {
    const json* results = Field(reply, "results");
    if (!results || !results->is_array()) return std::nullopt;
    ByUuid out;
    for (const auto& r : *results) {
        const std::string uuid = Str(r, "uuid").empty() ? Str(r, "query") : Str(r, "uuid");
        if (uuid.empty()) return std::nullopt;
        std::vector<Tag>& tags = out[Undash(uuid)];
        const json* arr = Field(r, "tags");
        if (!arr || !arr->is_array()) continue;  // not found
        for (const auto& t : *arr) {
            const std::string type = Str(t, "type");
            if (type.empty()) continue;
            Tag tag;
            tag.source = "Xadia";
            tag.shortText = type == "legit_sniper" ? "LS" : Initials(type);
            tag.label = Str(t, "label").empty() ? Label(type) : Str(t, "label");
            tag.reason = Str(t, "reason");
            tag.color = ParseHex(Str(t, "color"), ColorFor(type));
            const json* v = Field(t, "verified");
            tag.verified = !(v && v->is_boolean() && !v->get<bool>());  // null: type has no voting
            tags.push_back(std::move(tag));
        }
    }
    return out;
}

std::optional<std::vector<Tag>> WatcherTags(const json& reply, const std::string& uuid) {
    const json* listed = Field(reply, "blacklisted");
    if (!listed || !listed->is_boolean()) return std::nullopt;
    std::vector<Tag> tags;
    if (!listed->get<bool>()) return tags;
    const json* entry = Field(reply, "entry");
    if (!entry || !entry->is_object()) return std::nullopt;
    if (const std::string whose = Undash(Str(*entry, "uuid")); !whose.empty() && whose != Undash(uuid)) return tags;
    auto list = [&](const char* key) {
        std::vector<std::string> out;
        const json* v = Field(*entry, key);
        if (v && v->is_string()) out.push_back(v->get<std::string>());
        if (v && v->is_array())
            for (const auto& s : *v)
                if (s.is_string()) out.push_back(s.get<std::string>());
        return out;
    };
    // Entries with no status at all are the staff's own records.
    const auto status = list("status");
    const bool verified = status.empty() || std::any_of(status.begin(), status.end(), [](const std::string& s) {
                              return s == "confirmed" || s == "evidenced";
                          });
    auto types = list("type");
    std::string shown = Str(*entry, "tag_display");  // "[BC]"
    std::erase_if(shown, [](char c) { return c == '[' || c == ']' || c == ' '; });
    if (types.empty()) types.push_back(shown == "BC" ? "blatant" : shown == "CC" ? "closet" : "");
    std::string reason = Str(*entry, "detail");
    if (reason.empty())
        for (const auto& cheat : list("cheats")) reason += (reason.empty() ? "" : ", ") + cheat;
    for (const auto& type : types) {
        Tag tag;
        tag.source = "Watcher";
        tag.shortText = type == "blatant" ? "BC" : type == "closet" ? "CC" : !type.empty() ? Initials(type) : shown.empty() ? "W" : text::Cut(shown, 6);
        tag.label = type == "blatant"  ? "Blatant cheater"
                    : type == "closet" ? "Closet cheater"
                    : type.empty()     ? "Blacklisted"
                                       : Label(type);
        tag.reason = reason;
        tag.color = type == "annoying" ? 0xFFFF55 : type == "sniper" ? 0xFFAA00 : 0xFF5555;
        tag.verified = verified;
        tags.push_back(std::move(tag));
    }
    return tags;
}

std::optional<std::vector<Tag>> BordicTags(const json& reply) {
    const json* arr = Field(reply, "tags");
    if (!arr || !arr->is_array()) return std::nullopt;
    std::vector<Tag> out;
    for (const auto& t : *arr) {
        if (!t.is_object()) continue;
        Tag tag;
        tag.source = "Bordic";
        tag.shortText = Str(t, "text");
        if (tag.shortText.empty()) {
            // No text: use the icon, e.g. "mdi-alpha-s-circle" -> "S", "mdi-account-alert" -> "A".
            std::string icon = Str(t, "icon");
            if (icon.rfind("mdi-", 0) == 0) icon = icon.substr(4);
            if (icon.rfind("alpha-", 0) == 0 && icon.size() > 6) tag.shortText = std::string(1, (char)toupper((unsigned char)icon[6]));
            else if (!icon.empty()) tag.shortText = std::string(1, (char)toupper((unsigned char)icon[0]));
            else tag.shortText = "?";
        }
        tag.label = Str(t, "tooltip");
        if (tag.label.empty()) tag.label = tag.shortText;
        tag.shortText = text::Cut(tag.shortText, 12);

        // Each Bordic tag is one fact, told apart by its tooltip:
        //   "59ms"  "±7ms"                              ping: the PING column shows it, so dropped
        //   "19d"   "Playtime gap (ended 1mo8h ago)"    the account was away that long: shown, orange
        //   "EN"    "Alternative language: ENGLISH"     dropped (not wanted)
        //   "SL"    "Safelisted by System (8mo1w ago)"  shown, green
        // Anything else (blacklist marks) is a warning and can raise a notification.
        static const std::regex pingText(R"(^\d+ms$)");
        const std::string& tip = tag.label;
        if (std::regex_match(tag.shortText, pingText) || tip.rfind("\xC2\xB1", 0) == 0) continue;
        if (tip.rfind("Alternative language", 0) == 0) continue;
        const json* color = Field(t, "color");
        tag.color = color && color->is_number() ? (unsigned)color->get<double>() & 0xFFFFFF : 0xAAAAAA;
        if (tip.rfind("Safelisted", 0) == 0 || tag.shortText == "SL") {
            tag.color = 0x55FF55;
            tag.info = true;
            tag.legendText = "Safelisted";
        } else if (tip.rfind("Playtime gap", 0) == 0) {
            tag.color = 0xFFAA00;
            tag.info = true;
            tag.legendBadge = "19d";
            tag.legendText = "Playtime gap, how long the account was away";
        }
        out.push_back(std::move(tag));
    }
    return out;
}

}  // namespace goose::stats::parse
