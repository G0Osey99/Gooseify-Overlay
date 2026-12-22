#include "game/game.h"

#include <jni.h>

#include <atomic>
#include <cstdio>
#include <deque>
#include <mutex>
#include <optional>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iterator>
#include <map>
#include <regex>
#include <unordered_map>
#include <unordered_set>

#include <windows.h>

#include "config.h"
#include "game/autoplay.h"
#include "game/chat.h"
#include "game/jvm.h"
#include "game/internal.h"
#include "game/lookup.h"
#include "game/mappings.h"
#include "game/parse.h"
#include "notify.h"
#include "stats/hypixel.h"
#include "stats/session.h"
#include "ui/controls.h"
#include "util/crash.h"
#include "util/log.h"
#include "util/perf.h"

// The JNI game layer's core: resolving names, the per-frame tick, the chat print and send queues,
// and the menu's screen. The rest of the layer is in the files next to this one (see internal.h).
namespace goose::game::detail {
using namespace map;

jclass g_cls[ClsCount]{};
jmethodID g_meth[MethCount]{};
jfieldID g_fld[FldCount]{};
jmethodID g_listSize = nullptr, g_listGet = nullptr, g_listRemove = nullptr;
jmethodID g_collToArray = nullptr;
jobject g_mc = nullptr;

// Every JNI call into the game must leave no exception pending, or it would surface in game code.
bool Failed(JNIEnv* env) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionClear();
    return true;
}

std::string JavaString(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* utf = env->GetStringUTFChars(s, nullptr);  // modified UTF-8; same as UTF-8 for chat text
    std::string out = utf ? utf : "";
    if (utf) env->ReleaseStringUTFChars(s, utf);
    return out;
}

// Hypixel's hub NPCs are fake players with version-2 UUIDs; real accounts are version 4. Only
// trusted in hubs: in pregame and games, made-up profiles (scrambled names, maybe nicks) belong
// to real players, and hiding those would hide exactly the ones worth seeing.
bool IsNpcProfile(JNIEnv* env, jobject profile) {
    if (chat::CurrentPlace() != chat::Place::Hub) return false;
    if (!profile || !Has(profileId) || !Has(uuidVersion)) return false;
    jobject id = env->CallObjectMethod(profile, g_meth[profileId]);
    if (Failed(env) || !id) return false;
    const int version = env->CallIntMethod(id, g_meth[uuidVersion]);
    env->DeleteLocalRef(id);
    return !Failed(env) && version == 2;
}

jobject ChatGui(JNIEnv* env) {
    jobject gui = env->GetObjectField(g_mc, g_fld[ingameGUI]);
    if (Failed(env) || !gui) return nullptr;
    jobject chatGui = env->CallObjectMethod(gui, g_meth[getChatGUI]);
    return Failed(env) ? nullptr : chatGui;
}

}  // namespace goose::game::detail

namespace goose::game {

namespace {
using namespace map;
using namespace detail;

jclass g_list = nullptr;  // global ref to java.util.List
bool g_resolved = false;
std::atomic<bool> g_chatReadable{false};
jobject g_menuScreen = nullptr;  // global ref to the screen we opened for the menu, if any
int g_framebuffer = -1;
bool g_screenOpen = false;
bool g_chatOpen = false;

std::mutex g_queueMu;
std::deque<std::string> g_printQueue;
std::deque<std::string> g_sendQueue;  // lines to send as the player (guarded by g_queueMu)
ULONGLONG g_lastSend = 0;
std::atomic<bool> g_typingCommand{false};  // the open chat box holds /gs
std::atomic<ULONGLONG> g_enterAt{0};       // when Enter was pressed on it; 0: it wasn't
std::atomic<int> g_screenRequest{0};  // 0 none, 1 open, 2 close

// A descriptor written with MCP class names, rewritten with Notch names for vanilla.
// "Lnet/minecraft/client/Minecraft;" becomes "Lave;"; java and authlib classes stay as they are.
std::string NotchDesc(const char* desc) {
    std::string out;
    for (const char* p = desc; *p;) {
        if (*p != 'L') {
            out += *p++;
            continue;
        }
        const char* end = std::strchr(p, ';');
        if (!end) return desc;
        const std::string cls(p + 1, end);
        std::string renamed = cls;
        for (const auto& r : kNotchDescClasses)
            if (cls == r.mcp) renamed = r.notch;
        out += 'L' + renamed + ';';
        p = end + 1;
    }
    return out;
}

void Resolve(JNIEnv* env) {
    g_resolved = true;
    const jvm::Naming naming = jvm::Probe().naming;
    const bool srg = naming == jvm::Naming::McpSrg;
    const bool notch = naming == jvm::Naming::Notch;
    if (naming != jvm::Naming::Mcp && !srg && !notch) {
        GLOG("game layer: naming scheme '%s' has no mapping table yet", jvm::Name(naming));
        return;
    }
    auto memberName = [&](const MemberName& m) { return notch ? m.notch : srg ? m.srg : m.mcp; };
    auto memberDesc = [&](const MemberName& m) { return notch ? NotchDesc(m.desc) : std::string(m.desc); };

    for (int i = 0; i < ClsCount; ++i) {
        if (jclass c = jvm::LoadGameClass(env, notch ? kClasses[i].notch : kClasses[i].mcp)) {
            g_cls[i] = static_cast<jclass>(env->NewGlobalRef(c));
            env->DeleteLocalRef(c);
        }
    }
    for (int i = 0; i < MethCount; ++i) {
        const auto& m = kMethods[i];
        if (!g_cls[m.owner]) continue;
        const std::string desc = memberDesc(m);
        g_meth[i] = m.isStatic ? env->GetStaticMethodID(g_cls[m.owner], memberName(m), desc.c_str())
                               : env->GetMethodID(g_cls[m.owner], memberName(m), desc.c_str());
        if (Failed(env)) g_meth[i] = nullptr;
    }
    for (int i = 0; i < FldCount; ++i) {
        const auto& f = kFields[i];
        if (!g_cls[f.owner]) continue;
        g_fld[i] = f.isStatic ? env->GetStaticFieldID(g_cls[f.owner], memberName(f), memberDesc(f).c_str())
                              : env->GetFieldID(g_cls[f.owner], memberName(f), memberDesc(f).c_str());
        if (Failed(env)) g_fld[i] = nullptr;
    }

    jclass list = env->FindClass("java/util/List");
    g_list = static_cast<jclass>(env->NewGlobalRef(list));
    g_listSize = env->GetMethodID(list, "size", "()I");
    g_listGet = env->GetMethodID(list, "get", "(I)Ljava/lang/Object;");
    g_listRemove = env->GetMethodID(list, "remove", "(Ljava/lang/Object;)Z");
    if (Failed(env)) g_listRemove = nullptr;
    env->DeleteLocalRef(list);
    jclass coll = env->FindClass("java/util/Collection");
    g_collToArray = env->GetMethodID(coll, "toArray", "()[Ljava/lang/Object;");
    env->DeleteLocalRef(coll);

    int ok = 0, total = ClsCount + MethCount + FldCount;
    for (auto c : g_cls) ok += c != nullptr;
    for (auto m : g_meth) ok += m != nullptr;
    for (auto f : g_fld) ok += f != nullptr;
    GLOG("game layer: %d/%d mappings resolved (%s names)", ok, total, notch ? "Notch" : srg ? "SRG" : "MCP");
    for (int i = 0; i < MethCount; ++i) if (!g_meth[i]) GLOG("  missing %s", kMethods[i].label);
    for (int i = 0; i < FldCount; ++i) if (!g_fld[i]) GLOG("  missing %s", kFields[i].label);

    if (Has(getMinecraft)) {
        jobject mc = env->CallStaticObjectMethod(g_cls[Minecraft], g_meth[getMinecraft]);
        if (!Failed(env) && mc) g_mc = env->NewGlobalRef(mc);
    }

    g_chatReadable = g_mc && Has(ingameGUI) && Has(getChatGUI) && Has(chatLines) && Has(getChatComponent) &&
                     Has(getUpdatedCounter) && Has(getUnformattedText);
    if (g_chatReadable) chat::SetSource(chat::Source::Game);
}

void PrintQueued(JNIEnv* env) {
    {
        std::lock_guard lock(g_queueMu);
        if (g_printQueue.empty()) return;
    }
    jobject chatGui = ChatGui(env);
    if (!chatGui) return;  // the game is still starting: it keeps until there's a chat
    std::deque<std::string> queue;
    {
        std::lock_guard lock(g_queueMu);
        queue.swap(g_printQueue);
    }
    if (!Has(newChatComponentText) || !Has(printChatMessage)) return;
    for (const auto& msg : queue) {
        std::string text = "\xC2\xA7" "6[Gooseify] \xC2\xA7" "r" + msg;  // §6 gold prefix, §r reset
        jstring js = env->NewStringUTF(text.c_str());
        jobject comp = env->NewObject(g_cls[ChatComponentText], g_meth[newChatComponentText], js);
        if (!Failed(env) && comp) {
            env->CallVoidMethod(chatGui, g_meth[printChatMessage], comp);
            Failed(env);
            env->DeleteLocalRef(comp);
        }
        env->DeleteLocalRef(js);
    }
}

// Who is playing. Read again now and then: some clients can switch accounts without a restart.
void ReadSelf(JNIEnv* env) {
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if ((last && now - last < 5000) || !Has(getSession) || !Has(getUsername)) return;
    last = now;
    jobject session = env->CallObjectMethod(g_mc, g_meth[getSession]);
    if (Failed(env) || !session) return;
    auto name = static_cast<jstring>(env->CallObjectMethod(session, g_meth[getUsername]));
    if (!Failed(env) && name) session::SetSelf(JavaString(env, name));
}

// Lines Gooseify sends as you (AutoGG, /play, /locraw), one a second at most.
void SendQueued(JNIEnv* env) {
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastSend < 1000 || !Has(sendChatMessage) || !g_fld[thePlayer]) return;
    std::string msg;
    {
        std::lock_guard lock(g_queueMu);
        if (g_sendQueue.empty()) return;
        msg = std::move(g_sendQueue.front());
        g_sendQueue.pop_front();
    }
    jobject player = env->GetObjectField(g_mc, g_fld[thePlayer]);
    if (Failed(env) || !player) return;  // not in a world: dropped
    jstring js = env->NewStringUTF(msg.c_str());
    env->CallVoidMethod(player, g_meth[sendChatMessage], js);
    if (!Failed(env)) GLOG("sent: %s", msg.c_str());
    env->DeleteLocalRef(js);
    env->DeleteLocalRef(player);
    g_lastSend = now;
}

void HandleScreenRequest(JNIEnv* env) {
    const int req = g_screenRequest.exchange(0);
    if (!req) return;
    if (!Has(displayGuiScreen) || !Has(currentScreen) || (req == 1 && !Has(newGuiScreen))) {
        static bool logged = false;
        if (!logged) GLOG("can't open a game screen for the menu (mappings missing): the game may keep the mouse");
        logged = true;
        return;
    }
    jobject current = env->GetObjectField(g_mc, g_fld[currentScreen]);
    if (Failed(env)) return;

    if (req == 1 && !current && Has(newGuiScreen)) {
        // In game with the mouse grabbed: open a blank screen so the game lets go of the cursor. GuiScreen is
        // abstract in 1.8.9, so this only works where a client made it otherwise; the window procedure keeps
        // the mouse and keys from the game either way.
        jobject screen = env->NewObject(g_cls[GuiScreen], g_meth[newGuiScreen]);
        if (!Failed(env) && screen) {
            env->CallVoidMethod(g_mc, g_meth[displayGuiScreen], screen);
            if (!Failed(env)) g_menuScreen = env->NewGlobalRef(screen);
        } else {
            static bool logged = false;
            if (!std::exchange(logged, true)) GLOG("no blank game screen for the menu; input is kept from the game instead");
        }
    } else if (req == 2 && g_menuScreen) {
        if (current && env->IsSameObject(current, g_menuScreen)) {
            env->CallVoidMethod(g_mc, g_meth[displayGuiScreen], static_cast<jobject>(nullptr));  // back to the game, mouse grabbed again
            Failed(env);
        }
        env->DeleteGlobalRef(g_menuScreen);
        g_menuScreen = nullptr;
    }
}

// What's typed in the open chat box, or nothing if chat isn't open.
std::optional<std::string> TypedInChat(JNIEnv* env) {
    if (!g_cls[GuiChat] || !Has(currentScreen) || !Has(chatInput) || !Has(fieldText)) return std::nullopt;
    jobject screen = env->GetObjectField(g_mc, g_fld[currentScreen]);
    if (Failed(env) || !screen || !env->IsInstanceOf(screen, g_cls[GuiChat])) return std::nullopt;
    jobject field = env->GetObjectField(screen, g_fld[chatInput]);
    if (Failed(env) || !field) return std::nullopt;
    auto text = static_cast<jstring>(env->CallObjectMethod(field, g_meth[fieldText]));
    if (Failed(env) || !text) return std::nullopt;
    return JavaString(env, text);
}

// /gs <name>, typed in the game's chat. The game takes typed keys in 20 times a second, so after Enter
// this waits a moment for the last letters, then reads the name and closes the chat like the game would.
void WatchChatBox(JNIEnv* env) {
    const auto typed = TypedInChat(env);
    const auto command = typed ? chat::LookupCommand(*typed) : std::nullopt;
    g_typingCommand = command.has_value() && Has(displayGuiScreen);
    const ULONGLONG enter = g_enterAt;
    if (!enter || GetTickCount64() - enter < 150) return;
    g_enterAt = 0;
    if (!g_typingCommand) return;  // closed or changed in the meantime
    g_typingCommand = false;
    if (Has(addToSentMessages)) {  // so the up arrow brings it back
        if (jobject chatGui = ChatGui(env)) {
            env->CallVoidMethod(chatGui, g_meth[addToSentMessages], env->NewStringUTF(typed->c_str()));
            Failed(env);
        }
    }
    env->CallVoidMethod(g_mc, g_meth[displayGuiScreen], static_cast<jobject>(nullptr));
    Failed(env);
    lookup::Command(*command);
}

void ReadFramebuffer(JNIEnv* env) {
    static ULONGLONG last = 0;  // it only changes with the window's size, and is only for screenshots
    if (GetTickCount64() - last < 250) return;
    last = GetTickCount64();
    g_framebuffer = -1;
    if (!Has(getFramebuffer) || !Has(framebufferObject)) return;
    jobject fb = env->CallObjectMethod(g_mc, g_meth[getFramebuffer]);
    if (Failed(env) || !fb) return;
    g_framebuffer = env->GetIntField(fb, g_fld[framebufferObject]);
    if (Failed(env)) g_framebuffer = -1;
}
}  // namespace

void Tick() {
    JNIEnv* env = jvm::GameEnv();
    if (!env) return;
    // We're not inside a native method, so the JVM never frees our local refs: scope them per frame.
    if (env->PushLocalFrame(96) != JNI_OK) {
        Failed(env);
        return;
    }
    if (!g_resolved && jvm::Probe().gotMinecraft) {
        Resolve(env);
        if (g_mc) {
            const std::string how = "Press " + ui::controls::KeyName(Cfg().menuKey) + " for the menu";
            PrintChat("Loaded. " + how + ".");
            notify::PushAlways("Gooseify is loaded", how, 0x6CB4FF);  // the title screen has no chat to say it in
        }
    }
    // Long enough for any game to have started: this one's names aren't ones we know.
    static bool told = false;
    if (!g_resolved && !told && jvm::Probe().tryingMs > 120'000) {
        told = true;
        GLOG("game layer: gave up waiting; not Minecraft 1.8.9, or a client whose names aren't in the table");
        notify::PushAlways("Gooseify can't read this game", "It needs Minecraft 1.8.9, in vanilla, OptiFine, Forge or Lunar. Here only /who can be read, from the chat log", 0xF0625F);
    }
    if (g_mc) {
        g_readThisFrame = false;
        HandleScreenRequest(env);
        ReadSelf(env);
        if (Has(currentScreen)) {
            jobject screen = env->GetObjectField(g_mc, g_fld[currentScreen]);
            g_screenOpen = !Failed(env) && screen;
            g_chatOpen = g_screenOpen && g_cls[GuiChat] && env->IsInstanceOf(screen, g_cls[GuiChat]);
        }
        if (g_chatReadable) {
            const perf::Step step("chat");
            PollChat(env);
            ApplyTags(env);
        }
        crash::Guard("chat box", [&] { WatchChatBox(env); });
        crash::Guard("lookup", lookup::Tick);
        PrintQueued(env);
        crash::Guard("autoplay", [] { autoplay::Tick(); });
        SendQueued(env);
        ReadFramebuffer(env);
        {
            const perf::Step step("tab list");
            UpdateTab(env);
            crash::Guard("tab list", [&] { UpdateCustomTab(env); });
        }
        {
            const perf::Step step("sidebar");
            crash::Guard("place", [&] { UpdatePlace(env); });
        }
        const perf::Step step("Game HUD");
        crash::Guard("titles", [&] { WatchTitles(env); });
        if (g_fld[theWorld]) crash::Guard("game hud", [&] { UpdateGameHud(env); });
    }
    env->PopLocalFrame(nullptr);
}

void Shutdown() {
    JNIEnv* env = jvm::GameEnv();
    if (!env) return;
    // The key binding first, in its own guard, so nothing below can skip it.
    crash::Guard("tab key", [&] { ShutdownTabList(env); });
    if (g_mc && g_menuScreen) {
        g_screenRequest = 2;
        env->PushLocalFrame(16);
        HandleScreenRequest(env);
        env->PopLocalFrame(nullptr);
    }
    ShutdownChatReader(env);
    env->PushLocalFrame(32);
    ClearTab(env);  // put everyone's tab name back
    env->PopLocalFrame(nullptr);
    if (g_mc) env->DeleteGlobalRef(g_mc);
    g_mc = nullptr;
    for (auto& c : g_cls) {
        if (c) env->DeleteGlobalRef(c);
        c = nullptr;
    }
    if (g_list) env->DeleteGlobalRef(g_list);
    g_list = nullptr;
    chat::SetSource(chat::Source::Log);
}

void PrintChat(const std::string& msg) {
    std::lock_guard lock(g_queueMu);
    g_printQueue.push_back(msg);
}

void SendChat(const std::string& text) {
    const std::string msg = chat::Sendable(text);
    if (msg.empty()) return;
    std::lock_guard lock(g_queueMu);
    if (g_sendQueue.size() < 8) g_sendQueue.push_back(msg);
}

bool TakeEnter() {
    if (!g_typingCommand) return false;
    ULONGLONG none = 0;
    g_enterAt.compare_exchange_strong(none, GetTickCount64());  // held down, it repeats: the first counts
    return true;
}

void SetMenuScreen(bool open) { g_screenRequest = open ? 1 : 2; }

bool ScreenOpen() { return g_screenOpen; }
bool ChatOpen() { return g_chatOpen; }

int GameFramebuffer() { return g_framebuffer; }

std::vector<MappingStatus> Mappings() {
    std::vector<MappingStatus> out;
    if (!g_resolved) return out;
    for (int i = 0; i < ClsCount; ++i) out.push_back({kClasses[i].label, g_cls[i] != nullptr});
    for (int i = 0; i < MethCount; ++i) out.push_back({kMethods[i].label, g_meth[i] != nullptr});
    for (int i = 0; i < FldCount; ++i) out.push_back({kFields[i].label, g_fld[i] != nullptr});
    return out;
}

bool ChatReadable() { return g_chatReadable; }

}  // namespace goose::game
