#include "render/ui.h"

#include <algorithm>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "config.h"
#include "core.h"
#include "game/chat.h"
#include "game/game.h"
#include "game/jvm.h"
#include "game/log_watcher.h"
#include "imgui.h"

#include <windows.h>
#include "stats/encounters.h"
#include "stats/hypixel.h"
#include "stats/providers.h"
#include "stats/session.h"

namespace goose::ui {

namespace {
std::string Ago(long long unixSeconds) {
    const long long s = (long long)std::time(nullptr) - unixSeconds;
    if (s < 60) return "just now";
    if (s < 3600) return std::to_string(s / 60) + "m ago";
    if (s < 86400) return std::to_string(s / 3600) + "h ago";
    return std::to_string(s / 86400) + "d ago";
}

ImVec4 FkdrColor(double v) {
    if (v < 1) return {0.67f, 0.67f, 0.67f, 1};
    if (v < 3) return {1, 1, 1, 1};
    if (v < 5) return {1, 0.9f, 0.3f, 1};
    if (v < 10) return {1, 0.6f, 0.2f, 1};
    return {1, 0.3f, 0.3f, 1};
}

ImVec4 StarColor(double stars) {
    if (stars < 100) return {0.67f, 0.67f, 0.67f, 1};
    if (stars < 300) return {1, 1, 1, 1};
    if (stars < 500) return {1, 0.85f, 0.2f, 1};
    if (stars < 1000) return {0.3f, 0.9f, 1, 1};
    return {1, 0.4f, 1, 1};
}

ImVec4 Rgb(unsigned c, float alpha = 1) {
    return {((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, alpha};
}

// Coloured badges, e.g. "S BC"; unverified reports are dimmed. Hover (with the menu open) for details.
void DrawTags(const std::vector<stats::Tag>& tags) {
    bool first = true;
    for (const auto& t : tags) {
        if (!first) ImGui::SameLine(0, 4);
        first = false;
        ImGui::TextColored(Rgb(t.color, t.verified ? 1.f : 0.45f), "%s", t.shortText.c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s: %s%s%s%s", t.source.c_str(), t.label.c_str(), t.verified ? "" : " (unverified)",
                              t.reason.empty() ? "" : "\n", t.reason.c_str());
    }
}

void DrawWinstreak(const stats::BedwarsStats& r) {
    if (r.winstreak < 0) {
        ImGui::TextDisabled("?");  // hidden in the player's API settings
    } else if (r.winstreakFromBordic) {
        ImGui::TextColored({0.75f, 0.75f, 0.9f, 1}, r.winstreakApprox ? "~%d" : "%d", r.winstreak);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(r.winstreakApprox ? "Hidden on Hypixel; Bordic's estimate" : "Hidden on Hypixel; from Bordic");
    } else {
        ImGui::Text("%d", r.winstreak);
    }
}

// ---- Minecraft-formatted text (section sign + colour code) ----------------------------------
ImFont* g_tabFont = nullptr;
float g_tabFontScale = 1.0f;  // the tab font is rasterised larger than needed so scaling stays sharp

constexpr unsigned kMcColors[16] = {0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
                                    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF};

int McColorIndex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return -1;
}

std::string McPlain(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if ((unsigned char)s[i] == 0xC2 && i + 2 < s.size() && (unsigned char)s[i + 1] == 0xA7) {
            i += 2;  // skip the sign and its code
            continue;
        }
        out += s[i];
    }
    return out;
}

// One line of text with Minecraft colour codes. Formatting codes (bold etc.) are ignored.
void McText(const std::string& s, unsigned defaultColor = 0xFFFFFF) {
    unsigned color = defaultColor;
    std::string run;
    bool first = true;
    auto flush = [&] {
        if (run.empty()) return;
        if (!first) ImGui::SameLine(0, 0);
        first = false;
        ImGui::PushStyleColor(ImGuiCol_Text, Rgb(color));
        ImGui::TextUnformatted(run.c_str());
        ImGui::PopStyleColor();
        run.clear();
    };
    for (size_t i = 0; i < s.size(); ++i) {
        if ((unsigned char)s[i] == 0xC2 && i + 2 < s.size() && (unsigned char)s[i + 1] == 0xA7) {
            const char code = s[i + 2];
            i += 2;
            const int idx = McColorIndex(code);
            if (idx < 0 && code != 'r' && code != 'R') continue;  // bold, italic, obfuscated...
            flush();
            color = idx >= 0 ? kMcColors[idx] : defaultColor;
            continue;
        }
        run += s[i];
    }
    flush();
    if (first) ImGui::NewLine();  // keep empty lines as lines
}

// Header or footer: each line centred in the window.
void McCentered(const std::string& text) {
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(start, end - start);
        const float w = ImGui::CalcTextSize(McPlain(line).c_str()).x;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (avail > w) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - w) * 0.5f);
        McText(line);
        start = end + 1;
    }
}

// How long ago Bordic last recorded a player's ping: "2026-11-28" -> "23d", "1mo20d", "2y". Empty if today.
std::string PingAge(const std::string& day) {
    int y = 0, m = 0, d = 0;
    if (sscanf_s(day.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return {};
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    const time_t then = _mkgmtime(&tm);
    if (then == -1) return {};
    const long long days = ((long long)std::time(nullptr) - then) / 86400;
    if (days < 1) return {};
    if (days < 30) return std::to_string(days) + "d";
    if (days < 365) return std::to_string(days / 30) + "mo" + (days % 30 ? std::to_string(days % 30) + "d" : "");
    return std::to_string(days / 365) + "y";
}

ImVec4 PingColor(int ms) {
    if (ms <= 0) return {0.5f, 0.5f, 0.5f, 1};
    if (ms < 75) return Rgb(0x55FF55);
    if (ms < 150) return Rgb(0xFFFF55);
    if (ms < 300) return Rgb(0xFFAA00);
    return Rgb(0xFF5555);
}

// Gooseify's tab list, drawn while the tab key is held (the game's own is hidden then).
void DrawTabList() {
    const game::TabList& tab = game::CurrentTab();
    if (!tab.visible) return;

    std::vector<std::string> names;
    names.reserve(tab.players.size());
    for (const auto& p : tab.players) names.push_back(p.name);
    const auto stats = stats::Snapshot(names);

    const bool showMonthly = !Cfg().urchinKey.empty() && Cfg().urchinMonthly;
    const bool showTags = !Cfg().urchinKey.empty() || !Cfg().xadiaKey.empty() || !Cfg().watcherKey.empty() ||
                          !Cfg().bordicKey.empty();
    std::vector<const char*> headers = {"", "PLAYER", "HP", "STARS", "FKDR"};
    if (showMonthly) headers.push_back("MFKDR");
    for (const char* h : {"WLR", "WS", "PING"}) headers.push_back(h);
    if (showTags) headers.push_back("TAGS");

    // Some clients (Lunar) keep drawing their own list, so ours is opaque and at least as big as theirs.
    const ImGuiIO& io = ImGui::GetIO();
    const bool cover = tab.coverRight > tab.coverLeft && tab.coverBottom > tab.coverTop;
    const float top = cover ? (std::max)(2.f, tab.coverTop - 6) : 8.f;
    ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, top}, ImGuiCond_Always, {0.5f, 0});
    if (cover)
        ImGui::SetNextWindowSizeConstraints({tab.coverRight - tab.coverLeft + 16, tab.coverBottom - top + 6},
                                            {FLT_MAX, FLT_MAX});
    ImGui::SetNextWindowBgAlpha(1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, {0.07f, 0.07f, 0.09f, 1});
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, {0, 0, 0, 0});
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, {1, 1, 1, 0.04f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12, 8});
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {10, 3});
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
    if (g_tabFont) ImGui::PushFont(g_tabFont);
    if (ImGui::Begin("##gooseify_tab", nullptr, flags)) {
        ImGui::SetWindowFontScale(g_tabFontScale * Cfg().tabScale);
        if (!tab.header.empty()) McCentered(tab.header);

        // Centre the table when the window is wider than it (last frame's width).
        static float tableWidth = 0;
        const float avail = ImGui::GetContentRegionAvail().x;
        if (tableWidth > 0 && avail > tableWidth) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - tableWidth) * 0.5f);
        if (ImGui::BeginTable("tab", (int)headers.size(), ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
            for (const char* h : headers) ImGui::TableSetupColumn(h);
            ImGui::PushStyleColor(ImGuiCol_Text, {0.6f, 0.6f, 0.65f, 1});
            ImGui::TableHeadersRow();  // real headers, so their width counts when sizing columns
            ImGui::PopStyleColor();
            const float head = ImGui::GetTextLineHeight();
            for (size_t i = 0; i < tab.players.size(); ++i) {
                const auto& p = tab.players[i];
                const auto& s = stats[i];
                ImGui::TableNextRow();

                ImGui::TableNextColumn();  // face, then the hat layer on top (64x64 skin layout)
                if (p.skin) {
                    const auto tex = (ImTextureID)(uintptr_t)p.skin;
                    ImGui::Image(tex, {head, head}, {8 / 64.f, 8 / 64.f}, {16 / 64.f, 16 / 64.f});
                    ImGui::GetWindowDrawList()->AddImage(tex, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                         {40 / 64.f, 8 / 64.f}, {48 / 64.f, 16 / 64.f});
                } else {
                    ImGui::Dummy({head, head});
                }

                ImGui::TableNextColumn();
                McText(p.formatted);

                ImGui::TableNextColumn();
                if (p.health >= 0)
                    ImGui::TextColored(p.health >= 15 ? Rgb(0x55FF55) : p.health >= 8 ? Rgb(0xFFFF55) : Rgb(0xFF5555), "%d",
                                       p.health);

                const bool ok = s.state == stats::State::Ok;
                ImGui::TableNextColumn();
                if (ok)
                    ImGui::TextColored(StarColor(s.stars), "%d", (int)s.stars);
                else if (s.state == stats::State::Nicked)
                    ImGui::TextColored(Rgb(0xFF5555), "NICK");
                ImGui::TableNextColumn();
                if (ok) ImGui::TextColored(FkdrColor(s.Fkdr()), "%.2f", s.Fkdr());
                if (showMonthly) {
                    ImGui::TableNextColumn();
                    if (ok && s.HasMonthly() && (s.monthlyFinals || s.monthlyFinalDeaths))
                        ImGui::TextColored(FkdrColor(s.Mfkdr()), "%.2f", s.Mfkdr());
                }
                ImGui::TableNextColumn();
                if (ok) ImGui::Text("%.2f", s.Wlr());
                ImGui::TableNextColumn();
                if (ok) DrawWinstreak(s);
                // Hypixel sends every player's ping as 1 or 0, so prefer Bordic's recorded average.
                ImGui::TableNextColumn();
                if (s.pingAvg > 0) {
                    ImGui::TextColored(PingColor(s.pingAvg), "%d", s.pingAvg);
                    if (const std::string age = PingAge(s.pingDay); !age.empty()) {  // how old Bordic's figure is
                        ImGui::SameLine(0, 5);
                        ImGui::TextDisabled("%s", age.c_str());
                    }
                } else if (p.ping > 1)
                    ImGui::TextColored(PingColor(p.ping), "%d", p.ping);
                else
                    ImGui::TextDisabled("-");
                if (showTags) {
                    ImGui::TableNextColumn();
                    DrawTags(s.tags);
                }
            }
            ImGui::EndTable();
            tableWidth = ImGui::GetItemRectSize().x;
        }
        if (!tab.footer.empty()) McCentered(tab.footer);
    }
    ImGui::End();
    if (g_tabFont) ImGui::PopFont();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(3);
}

void DrawOverlay(bool menuOpen) {
    std::vector<std::string> players = chat::Players();
    if (players.empty() && chat::Parties().empty() && !menuOpen) return;

    auto rows = stats::Snapshot(players);
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        if ((a.state == stats::State::Ok) != (b.state == stats::State::Ok)) return a.state == stats::State::Ok;
        return a.Fkdr() > b.Fkdr();
    });

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;
    if (!menuOpen) flags |= ImGuiWindowFlags_NoInputs;  // click-through while you play
    ImGui::SetNextWindowPos({10, 10}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.6f);
    if (!ImGui::Begin("Bed Wars", nullptr, flags)) {
        ImGui::End();
        return;
    }
    if (rows.empty())
        ImGui::TextDisabled(chat::CurrentPlace() == chat::Place::Pregame
                                ? "Players fill in when the game starts (or /who now)."
                                : "No players yet. They fill in when a Bed Wars game starts.");

    const auto parties = chat::Parties();
    if (!parties.empty()) {
        std::string line = "Parties:";
        for (const auto& p : parties) line += " " + std::to_string(p.size) + (p.includesYou ? " (you)" : "");
        ImGui::TextColored({1, 0.85f, 0.3f, 1}, "%s", line.c_str());
    }

    const std::string server = chat::CurrentGameKey();
    const bool showMonthly = !Cfg().urchinKey.empty() && Cfg().urchinMonthly;
    const bool showTags = !Cfg().urchinKey.empty() || !Cfg().xadiaKey.empty() || !Cfg().watcherKey.empty() ||
                          !Cfg().bordicKey.empty();
    std::vector<const char*> headers = {"Player", "Seen", "Stars", "FKDR"};
    if (showMonthly) headers.push_back("MFKDR");
    for (const char* h : {"WLR", "Finals", "Wins", "WS"}) headers.push_back(h);
    if (showTags) headers.push_back("Tags");
    if (!rows.empty() && ImGui::BeginTable("bw", (int)headers.size(),
                                           ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX)) {
        for (const char* h : headers) ImGui::TableSetupColumn(h);
        ImGui::TableHeadersRow();
        for (const auto& r : rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.name.c_str());
            ImGui::TableNextColumn();
            // Earlier games together; blank for someone new.
            if (const int seen = encounters::TimesBefore(r.name, server); seen > 0)
                ImGui::TextColored(seen >= 3 ? ImVec4(1, 0.6f, 0.2f, 1) : ImVec4(0.8f, 0.8f, 0.8f, 1), "%dx", seen);
            ImGui::TableNextColumn();
            switch (r.state) {
                case stats::State::Pending: ImGui::TextDisabled("..."); continue;
                case stats::State::Nicked: ImGui::TextColored({1, 0.3f, 0.3f, 1}, "NICK"); continue;
                case stats::State::NoKey: ImGui::TextDisabled("no API key"); continue;
                case stats::State::Error: ImGui::TextDisabled("%s", r.error.c_str()); continue;
                case stats::State::Ok: break;
            }
            ImGui::TextColored(StarColor(r.stars), "%d", (int)r.stars);
            ImGui::TableNextColumn();
            ImGui::TextColored(FkdrColor(r.Fkdr()), "%.2f", r.Fkdr());
            if (showMonthly) {
                ImGui::TableNextColumn();
                if (!r.HasMonthly() || (r.monthlyFinals == 0 && r.monthlyFinalDeaths == 0))
                    ImGui::TextDisabled("-");
                else
                    ImGui::TextColored(FkdrColor(r.Mfkdr()), "%.2f", r.Mfkdr());
            }
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", r.Wlr());
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.finals);
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.wins);
            ImGui::TableNextColumn();
            DrawWinstreak(r);
            if (showTags) {
                ImGui::TableNextColumn();
                DrawTags(r.tags);
            }
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

double Ratio(int a, int b) { return b ? (double)a / b : a; }

// One "label  session (overall)" row; the session value is green when it beats your overall ratio.
void RatioRow(const char* label, double session, double overall) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImVec4 col = session >= overall ? ImVec4(0.4f, 1, 0.4f, 1) : ImVec4(1, 0.5f, 0.4f, 1);
    ImGui::TextColored(col, "%.2f", session);
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%.2f", overall);
}

void CountRow(const char* label, int a, int b) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImGui::Text("%d / %d", a, b);
    ImGui::TableNextColumn();
}

void DrawSession(bool menuOpen) {
    const session::View v = session::Get();
    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;
    if (!menuOpen) flags |= ImGuiWindowFlags_NoInputs;
    ImGui::SetNextWindowPos({10, 260}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.6f);
    if (!ImGui::Begin("Session Stats", nullptr, flags)) {
        ImGui::End();
        return;
    }
    if (!v.ready) {
        ImGui::TextDisabled("%s", v.status.c_str());
        ImGui::End();
        return;
    }
    const auto& d = v.delta;
    const auto& o = v.overall;
    ImGui::Text("%lld:%02lld:%02lld   %d games   WS %s", v.seconds / 3600, v.seconds / 60 % 60, v.seconds % 60,
                d.wins + d.losses, o.winstreak < 0 ? "?" : std::to_string(o.winstreak).c_str());
    if (ImGui::BeginTable("session", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX)) {
        ImGui::TableSetupColumn("");
        ImGui::TableSetupColumn("Session");
        ImGui::TableSetupColumn("Overall");
        ImGui::TableHeadersRow();
        RatioRow("FKDR", Ratio(d.finals, d.finalDeaths), o.Fkdr());
        RatioRow("WLR", Ratio(d.wins, d.losses), o.Wlr());
        RatioRow("BBLR", Ratio(d.beds, d.bedsLost), o.Bblr());
        CountRow("Finals", d.finals, d.finalDeaths);
        CountRow("Wins", d.wins, d.losses);
        CountRow("Beds", d.beds, d.bedsLost);
        ImGui::EndTable();
    }
    if (!v.status.empty()) ImGui::TextDisabled("%s", v.status.c_str());
    else if (v.updatedAgo >= 0) ImGui::TextDisabled("%supdated %llds ago", v.live ? "live from chat, API " : "", v.updatedAgo);
    if (menuOpen && ImGui::SmallButton("Reset session")) session::Reset();
    ImGui::End();
}

// One key field per service. Keys are only applied on Save, so a half-typed key isn't sent anywhere.
void DrawServices() {
    struct KeyField {
        const char* label;
        std::string* value;
        const char* where;
        char buf[128];
        bool loaded;
    };
    static KeyField fields[] = {
        {"Urchin", &Cfg().urchinKey, "Urchin's Discord bot", {}, false},
        {"Xadia", &Cfg().xadiaKey, "Xadia's Discord bot: /key generate", {}, false},
        {"Watcher", &Cfg().watcherKey, "Watcher's Discord bot: /apikey", {}, false},
        {"Bordic", &Cfg().bordicKey, "Vega's Discord bot (optional)", {}, false},
    };
    const auto statuses = stats::providers::Statuses();
    auto statusLine = [&](const char* name) {
        for (const auto& s : statuses) {
            if (strcmp(s.name, name) != 0) continue;
            if (!s.active && !s.lastError.empty())
                ImGui::TextColored({1, 0.4f, 0.4f, 1}, "%s", s.lastError.c_str());
            else if (s.active)
                ImGui::TextDisabled("%d looked up, %d failed%s%s", s.ok, s.failed, s.lastError.empty() ? "" : "; last: ",
                                    s.lastError.c_str());
        }
    };

    bool changed = false;
    for (auto& f : fields) {
        if (!f.loaded) {
            strncpy_s(f.buf, f.value->c_str(), _TRUNCATE);
            f.loaded = true;
        }
        ImGui::PushID(f.label);
        ImGui::SeparatorText(f.label);
        ImGui::SetNextItemWidth(260);
        ImGui::InputTextWithHint("##key", "API key", f.buf, sizeof f.buf, ImGuiInputTextFlags_Password);
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            *f.value = f.buf;
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("from %s", f.where);
        if (f.value == &Cfg().urchinKey) changed |= ImGui::Checkbox("Monthly FKDR (MFKDR)", &Cfg().urchinMonthly);
        if (f.value == &Cfg().xadiaKey) changed |= ImGui::Checkbox("Verified reports only", &Cfg().xadiaVerifiedOnly);
        if (f.value == &Cfg().bordicKey)
            changed |= ImGui::Checkbox("Ping, and winstreak when a player hides it (no key needed)", &Cfg().bordicWinstreak);
        statusLine(f.label);
        ImGui::PopID();
    }

    if (changed) {
        SaveConfig();
        stats::providers::ApplyConfig();
    }
}

void DrawMenu() {
    static char key[128] = {};
    static char logPath[512] = {};
    static bool loaded = false;
    if (!loaded) {
        strncpy_s(key, Cfg().hypixelApiKey.c_str(), _TRUNCATE);
        strncpy_s(logPath, Cfg().logPathOverride.c_str(), _TRUNCATE);
        loaded = true;
    }

    ImGui::SetNextWindowSize({480, 340}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Gooseify")) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginTabBar("tabs")) {
        if (ImGui::BeginTabItem("Overlay")) {
            if (ImGui::Checkbox("Show Bed Wars overlay", &Cfg().overlayVisible)) SaveConfig();
            ImGui::SetNextItemWidth(220);
            if (ImGui::Combo("Tab list", &Cfg().tabMode, "Game's own\0Game's own + stars and FKDR\0Gooseify\0")) SaveConfig();
            if (Cfg().tabMode == 2) {
                ImGui::SetNextItemWidth(220);
                if (ImGui::SliderFloat("Tab list size", &Cfg().tabScale, 0.6f, 2.0f, "%.1fx")) SaveConfig();
            }
            if (ImGui::Checkbox("FKDR tags in chat", &Cfg().chatTags)) SaveConfig();
            if (ImGui::Checkbox("Session Stats", &Cfg().sessionHud)) SaveConfig();

            ImGui::SeparatorText("Hypixel API key");
            ImGui::InputText("##key", key, sizeof key, ImGuiInputTextFlags_Password);
            ImGui::SameLine();
            if (ImGui::Button("Save key")) {
                Cfg().hypixelApiKey = key;
                SaveConfig();
                stats::SetApiKey(key);
            }
            ImGui::TextDisabled("Get one at developer.hypixel.net");

            ImGui::SeparatorText("latest.log");
            ImGui::InputText("##log", logPath, sizeof logPath);
            ImGui::SameLine();
            if (ImGui::Button("Use path")) {
                Cfg().logPathOverride = logPath;
                SaveConfig();
                logwatch::SetPathOverride(logPath);
            }
            ImGui::TextDisabled("Leave empty to find it automatically.");

            ImGui::Separator();
            if (ImGui::Button("Clear stats cache")) stats::ClearCache();
            ImGui::SameLine();
            if (ImGui::Button("Unload Gooseify")) RequestUnload();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Services")) {
            DrawServices();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Encounters")) {
            static char filter[32] = "";
            ImGui::SetNextItemWidth(180);
            ImGui::InputTextWithHint("##filter", "search names", filter, sizeof filter);
            ImGui::SameLine();
            ImGui::TextDisabled("%zu players", encounters::Count());
            const auto list = encounters::Recent(filter, 300);
            if (list.empty()) ImGui::TextDisabled("Nobody yet. Players are added when you /who in a game.");
            if (!list.empty() && ImGui::BeginTable("enc", 4,
                                                   ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                                       ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX,
                                                   {0, 220})) {
                ImGui::TableSetupScrollFreeze(0, 1);
                for (const char* h : {"Player", "Games", "Last seen", "First seen"}) ImGui::TableSetupColumn(h);
                ImGui::TableHeadersRow();
                for (const auto& e : list) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(e.name.c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%d", e.games);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(Ago(e.last).c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("%s", Ago(e.first).c_str());
                }
                ImGui::EndTable();
            }
            static bool confirm = false;
            if (!confirm && ImGui::SmallButton("Clear history")) confirm = true;
            if (confirm) {
                ImGui::TextColored({1, 0.5f, 0.4f, 1}, "Delete all %zu encounters?", encounters::Count());
                ImGui::SameLine();
                if (ImGui::SmallButton("Delete")) {
                    encounters::Clear();
                    confirm = false;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Keep")) confirm = false;
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Debug")) {
            const auto& p = jvm::Probe();
            ImGui::Text("JavaVM:    %s", p.vmFound ? "found" : "not found");
            ImGui::Text("Launcher:  %s", jvm::Name(p.launcher));
            ImGui::Text("Naming:    %s", jvm::Name(p.naming));
            ImGui::Text("Probe:     %s", p.detail.c_str());
            std::string log = logwatch::ActivePath();
            ImGui::TextWrapped("Log:       %s", log.empty() ? "(none found)" : log.c_str());
            const std::string srv = chat::Server();
            ImGui::Text("Server:    %s", srv.empty() ? "(unknown)" : srv.c_str());
            ImGui::Text("Place:     %s (game key %s)", chat::Name(chat::CurrentPlace()), chat::CurrentGameKey().c_str());
            ImGui::Text("Lobby:     %d players, %d parties", (int)chat::Players().size(), (int)chat::Parties().size());
            ImGui::Text("Chat from: %s", chat::Name(chat::CurrentSource()));
            ImGui::Text("Game FBO:  %d", game::GameFramebuffer());
            ImGui::Text("FPS:       %.0f", ImGui::GetIO().Framerate);

            auto maps = game::Mappings();
            int ok = 0;
            for (const auto& m : maps) ok += m.ok;
            if (ImGui::CollapsingHeader(("Mappings " + std::to_string(ok) + "/" + std::to_string(maps.size())).c_str())) {
                for (const auto& m : maps)
                    ImGui::TextColored(m.ok ? ImVec4(0.4f, 1, 0.4f, 1) : ImVec4(1, 0.4f, 0.4f, 1), "%s %s",
                                       m.ok ? "ok  " : "MISS", m.label);
            }
            if (ImGui::Button("Test chat message")) game::PrintChat("Chat output works.");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}
}  // namespace

void InitFonts(int screenHeight) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->AddFontDefault();  // stays the default font for the overlay and menu
    // The tab list uses Segoe UI with Segoe UI Symbol merged in for Hypixel's stars and hearts.
    const float base = (std::max)(14.f, (std::min)(36.f, screenHeight / 56.f));
    const float raster = base * 1.5f;
    if (GetFileAttributesW(L"C:\\Windows\\Fonts\\segoeuib.ttf") == INVALID_FILE_ATTRIBUTES) return;
    g_tabFont = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", raster);
    if (!g_tabFont) return;
    g_tabFontScale = base / raster;
    if (GetFileAttributesW(L"C:\\Windows\\Fonts\\seguisym.ttf") != INVALID_FILE_ATTRIBUTES) {
        static const ImWchar symbols[] = {0x2600, 0x27BF, 0};  // miscellaneous symbols and dingbats
        ImFontConfig merge;
        merge.MergeMode = true;
        io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\seguisym.ttf", raster, &merge, symbols);
    }
}

void Draw(bool menuOpen) {
    if (Cfg().tabMode == 2) DrawTabList();
    if (Cfg().overlayVisible) DrawOverlay(menuOpen);
    if (Cfg().sessionHud) DrawSession(menuOpen);
    if (menuOpen) DrawMenu();
}

}  // namespace goose::ui
