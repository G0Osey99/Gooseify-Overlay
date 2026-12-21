#include "stats/tag_parse.h"

#include <cctype>
#include <cstdlib>
#include <regex>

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

std::string Undash(std::string u) {
    std::erase(u, '-');
    for (char& c : u) c = (char)tolower((unsigned char)c);
    return u;
}
}  // namespace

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

std::vector<Tag> UrchinTags(const json& reply) {
    std::vector<Tag> tags;
    const json* arr = Field(reply, "tags");
    if (!arr || !arr->is_array()) return tags;
    for (const auto& t : *arr) {
        std::string type = Str(t, "tag_type");
        if (type.empty()) continue;
        Tag tag;
        tag.source = "Urchin";
        tag.shortText = Initials(type);
        tag.label = Label(type);
        tag.reason = Str(t, "reason");
        tag.color = ColorFor(type);
        tags.push_back(std::move(tag));
    }
    return tags;
}

std::vector<Tag> XadiaTags(const json& reply) {
    std::vector<Tag> tags;
    const json* arr = Field(reply, "tags");
    if (!arr || !arr->is_array()) return tags;
    for (const auto& t : *arr) {
        std::string type = Str(t, "type");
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
    return tags;
}

std::vector<Tag> WatcherTags(const json& reply, const std::string& uuid) {
    std::vector<Tag> tags;
    const json* listed = Field(reply, "blacklisted");
    const json* entry = Field(reply, "entry");
    if (!listed || !listed->is_boolean() || !listed->get<bool>() || !entry || !entry->is_object() ||
        Undash(Str(*entry, "uuid")) != Undash(uuid))
        return tags;
    std::string type;
    const json* types = Field(*entry, "type");
    if (types && types->is_array() && !types->empty() && (*types)[0].is_string()) type = (*types)[0];
    bool evidenced = false;
    const json* status = Field(*entry, "status");
    if (status && status->is_array())
        for (const auto& s : *status) evidenced |= s.is_string() && s.get<std::string>() == "evidenced";
    Tag tag;
    tag.source = "Watcher";
    tag.shortText = type == "blatant" ? "BC" : type == "closet" ? "CC" : type.empty() ? "W" : Initials(type);
    tag.label = type == "blatant"  ? "Blatant cheater"
                : type == "closet" ? "Closet cheater"
                : type.empty()     ? "Blacklisted"
                                   : Label(type);
    tag.reason = Str(*entry, "detail");
    tag.color = type == "annoying" ? 0xFFFF55 : type == "sniper" ? 0xFFAA00 : 0xFF5555;
    tag.verified = evidenced;
    tags.push_back(std::move(tag));
    return tags;
}

std::vector<Tag> BordicTags(const json& arr) {
    std::vector<Tag> out;
    if (!arr.is_array()) return out;
    for (const auto& t : arr) {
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
        if (tag.shortText.size() > 12) tag.shortText = tag.shortText.substr(0, 12);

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
