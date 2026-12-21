#include "game/game.h"

#include <jni.h>

#include <atomic>
#include <deque>
#include <mutex>

#include "game/chat.h"
#include "game/jvm.h"
#include "game/mappings.h"
#include "util/log.h"

namespace goose::game {

namespace {
using namespace map;

// Resolved handles. Classes are global refs; IDs stay valid while the class is loaded.
jclass g_cls[ClsCount]{};
jmethodID g_meth[MethCount]{};
jfieldID g_fld[FldCount]{};
jclass g_list = nullptr;
jmethodID g_listSize = nullptr, g_listGet = nullptr;
bool g_resolved = false;
std::atomic<bool> g_chatReadable{false};

jobject g_mc = nullptr;          // global ref to the Minecraft singleton
jobject g_menuScreen = nullptr;  // global ref to the screen we opened for the menu, if any
int g_framebuffer = -1;

// Chat polling state: newest line counter we've handled, and the lines at that counter.
bool g_chatPrimed = false;
int g_lastCounter = -1;
std::vector<jobject> g_seenAtLast;

std::mutex g_queueMu;
std::deque<std::string> g_printQueue;
std::atomic<int> g_screenRequest{0};  // 0 none, 1 open, 2 close

// Every JNI call into the game must leave no exception pending, or it would surface in game code.
bool Failed(JNIEnv* env) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionClear();
    return true;
}

bool Has(Meth m) { return g_meth[m] != nullptr; }
bool Has(Fld f) { return g_fld[f] != nullptr; }

void Resolve(JNIEnv* env) {
    g_resolved = true;
    const jvm::Naming naming = jvm::Probe().naming;
    const bool srg = naming == jvm::Naming::McpSrg;
    if (naming != jvm::Naming::Mcp && !srg) {
        GLOG("game layer: naming scheme '%s' has no mapping table yet", jvm::Name(naming));
        return;
    }

    for (int i = 0; i < ClsCount; ++i) {
        if (jclass c = jvm::LoadGameClass(env, kClasses[i].mcp)) {
            g_cls[i] = static_cast<jclass>(env->NewGlobalRef(c));
            env->DeleteLocalRef(c);
        }
    }
    for (int i = 0; i < MethCount; ++i) {
        const auto& m = kMethods[i];
        if (!g_cls[m.owner]) continue;
        const char* name = srg ? m.srg : m.mcp;
        g_meth[i] = m.isStatic ? env->GetStaticMethodID(g_cls[m.owner], name, m.desc)
                               : env->GetMethodID(g_cls[m.owner], name, m.desc);
        if (Failed(env)) g_meth[i] = nullptr;
    }
    for (int i = 0; i < FldCount; ++i) {
        const auto& f = kFields[i];
        if (!g_cls[f.owner]) continue;
        g_fld[i] = env->GetFieldID(g_cls[f.owner], srg ? f.srg : f.mcp, f.desc);
        if (Failed(env)) g_fld[i] = nullptr;
    }

    jclass list = env->FindClass("java/util/List");
    g_list = static_cast<jclass>(env->NewGlobalRef(list));
    g_listSize = env->GetMethodID(list, "size", "()I");
    g_listGet = env->GetMethodID(list, "get", "(I)Ljava/lang/Object;");
    env->DeleteLocalRef(list);

    int ok = 0, total = ClsCount + MethCount + FldCount;
    for (auto c : g_cls) ok += c != nullptr;
    for (auto m : g_meth) ok += m != nullptr;
    for (auto f : g_fld) ok += f != nullptr;
    GLOG("game layer: %d/%d mappings resolved (%s names)", ok, total, srg ? "SRG" : "MCP");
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

std::string JavaString(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* utf = env->GetStringUTFChars(s, nullptr);  // modified UTF-8; same as UTF-8 for chat text
    std::string out = utf ? utf : "";
    if (utf) env->ReleaseStringUTFChars(s, utf);
    return out;
}

jobject ChatGui(JNIEnv* env) {
    jobject gui = env->GetObjectField(g_mc, g_fld[ingameGUI]);
    if (Failed(env) || !gui) return nullptr;
    jobject chatGui = env->CallObjectMethod(gui, g_meth[getChatGUI]);
    return Failed(env) ? nullptr : chatGui;
}

bool SeenAtLast(JNIEnv* env, jobject line) {
    for (jobject seen : g_seenAtLast)
        if (env->IsSameObject(seen, line)) return true;
    return false;
}

// New chat lines are inserted at index 0 of GuiNewChat.chatLines, each stamped with the HUD tick
// it arrived on. We walk from the newest line until we reach ones we've already handled.
void PollChat(JNIEnv* env) {
    jobject chatGui = ChatGui(env);
    if (!chatGui) return;
    jobject lines = env->GetObjectField(chatGui, g_fld[chatLines]);
    if (Failed(env) || !lines) return;
    const int n = env->CallIntMethod(lines, g_listSize);
    if (Failed(env) || n <= 0) return;

    std::vector<std::string> fresh;  // newest first
    int newest = -1;
    for (int i = 0; i < n; ++i) {
        jobject line = env->CallObjectMethod(lines, g_listGet, i);
        if (Failed(env) || !line) break;
        const int counter = env->CallIntMethod(line, g_meth[getUpdatedCounter]);
        if (Failed(env)) break;
        if (i == 0) newest = counter;
        if (counter < g_lastCounter || (counter == g_lastCounter && SeenAtLast(env, line))) {
            env->DeleteLocalRef(line);
            break;
        }
        if (g_chatPrimed) {
            jobject comp = env->CallObjectMethod(line, g_meth[getChatComponent]);
            if (!Failed(env) && comp) {
                auto text = static_cast<jstring>(env->CallObjectMethod(comp, g_meth[getUnformattedText]));
                if (!Failed(env)) fresh.push_back(JavaString(env, text));
                if (text) env->DeleteLocalRef(text);
                env->DeleteLocalRef(comp);
            }
        }
        env->DeleteLocalRef(line);
    }

    if (newest >= 0 && (newest != g_lastCounter || !fresh.empty() || !g_chatPrimed)) {
        // Remember every line stamped with the newest counter, so we don't handle them twice.
        for (jobject r : g_seenAtLast) env->DeleteGlobalRef(r);
        g_seenAtLast.clear();
        for (int i = 0; i < n; ++i) {
            jobject line = env->CallObjectMethod(lines, g_listGet, i);
            if (Failed(env) || !line) break;
            const int counter = env->CallIntMethod(line, g_meth[getUpdatedCounter]);
            if (Failed(env) || counter != newest) {
                env->DeleteLocalRef(line);
                break;
            }
            g_seenAtLast.push_back(env->NewGlobalRef(line));
            env->DeleteLocalRef(line);
        }
        g_lastCounter = newest;
    }
    g_chatPrimed = true;  // lines already in chat when we loaded are history, not news

    for (auto it = fresh.rbegin(); it != fresh.rend(); ++it) chat::OnMessage(*it);  // oldest first
}

void PrintQueued(JNIEnv* env) {
    std::deque<std::string> queue;
    {
        std::lock_guard lock(g_queueMu);
        queue.swap(g_printQueue);
    }
    if (queue.empty() || !Has(newChatComponentText) || !Has(printChatMessage)) return;
    jobject chatGui = ChatGui(env);
    if (!chatGui) return;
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

void HandleScreenRequest(JNIEnv* env) {
    const int req = g_screenRequest.exchange(0);
    if (!req || !Has(displayGuiScreen) || !Has(currentScreen)) return;
    jobject current = env->GetObjectField(g_mc, g_fld[currentScreen]);
    if (Failed(env)) return;

    if (req == 1 && !current && Has(newGuiScreen)) {
        // In game with the mouse grabbed: open a blank screen so the game lets go of the cursor.
        jobject screen = env->NewObject(g_cls[GuiScreen], g_meth[newGuiScreen]);
        if (!Failed(env) && screen) {
            env->CallVoidMethod(g_mc, g_meth[displayGuiScreen], screen);
            if (!Failed(env)) g_menuScreen = env->NewGlobalRef(screen);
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

void ReadFramebuffer(JNIEnv* env) {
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
    if (env->PushLocalFrame(64) != JNI_OK) {
        Failed(env);
        return;
    }
    if (!g_resolved) {
        Resolve(env);
        if (g_mc) PrintChat("Loaded. Press Right Shift for the menu.");
    }
    if (g_mc) {
        HandleScreenRequest(env);
        if (g_chatReadable) PollChat(env);
        PrintQueued(env);
        ReadFramebuffer(env);
    }
    env->PopLocalFrame(nullptr);
}

void Shutdown() {
    JNIEnv* env = jvm::GameEnv();
    if (!env) return;
    if (g_mc && g_menuScreen) {
        g_screenRequest = 2;
        env->PushLocalFrame(16);
        HandleScreenRequest(env);
        env->PopLocalFrame(nullptr);
    }
    for (jobject r : g_seenAtLast) env->DeleteGlobalRef(r);
    g_seenAtLast.clear();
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

void SetMenuScreen(bool open) { g_screenRequest = open ? 1 : 2; }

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
