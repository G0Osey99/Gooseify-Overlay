#include "game/jvm.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>

#include "util/log.h"

namespace goose::jvm {

namespace {
JavaVM* g_vm = nullptr;
jobject g_loader = nullptr;  // global ref to the game thread's context class loader
ProbeResult g_probe;

Launcher GuessLauncher() {
    std::wstring cmd = GetCommandLineW();
    std::transform(cmd.begin(), cmd.end(), cmd.begin(), [](wchar_t c) { return (wchar_t)std::towlower(c); });
    if (cmd.find(L"lunar") != std::wstring::npos || cmd.find(L"moonsworth") != std::wstring::npos) return Launcher::Lunar;
    if (cmd.find(L"badlion") != std::wstring::npos || cmd.find(L"blclient") != std::wstring::npos) return Launcher::Badlion;
    if (cmd.find(L"fml") != std::wstring::npos || cmd.find(L"forge") != std::wstring::npos) return Launcher::Forge;
    if (cmd.find(L"optifine") != std::wstring::npos) return Launcher::OptiFine;
    return Launcher::Vanilla;
}

bool ClearException(JNIEnv* env) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionClear();
    return true;
}

// Calls a static no-arg getter and reports whether it returned an object.
bool TryStaticGetter(JNIEnv* env, jclass cls, const char* name, const char* sig) {
    jmethodID m = env->GetStaticMethodID(cls, name, sig);
    if (ClearException(env) || !m) return false;
    jobject obj = env->CallStaticObjectMethod(cls, m);
    if (ClearException(env)) return false;
    bool ok = obj != nullptr;
    if (obj) env->DeleteLocalRef(obj);
    return ok;
}
}  // namespace

bool Init() {
    HMODULE jvmDll = GetModuleHandleW(L"jvm.dll");
    if (!jvmDll) return false;
    using GetVMs = jint(JNICALL*)(JavaVM**, jsize, jsize*);
    auto getVMs = reinterpret_cast<GetVMs>(GetProcAddress(jvmDll, "JNI_GetCreatedJavaVMs"));
    jsize count = 0;
    if (!getVMs || getVMs(&g_vm, 1, &count) != JNI_OK || count == 0) return false;
    g_probe.vmFound = true;
    g_probe.launcher = GuessLauncher();
    return true;
}

jclass LoadGameClass(JNIEnv* env, const char* dottedName) {
    if (!g_loader) return nullptr;
    jclass loaderCls = env->GetObjectClass(g_loader);
    jmethodID loadClass = env->GetMethodID(loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    env->DeleteLocalRef(loaderCls);
    jstring name = env->NewStringUTF(dottedName);
    auto cls = static_cast<jclass>(env->CallObjectMethod(g_loader, loadClass, name));
    env->DeleteLocalRef(name);
    if (ClearException(env)) return nullptr;  // ClassNotFoundException
    return cls;
}

namespace {
void ProbeImpl(JNIEnv* env) {
    jclass threadCls = env->FindClass("java/lang/Thread");
    jobject thread = env->CallStaticObjectMethod(
        threadCls, env->GetStaticMethodID(threadCls, "currentThread", "()Ljava/lang/Thread;"));
    jobject loader = env->CallObjectMethod(
        thread, env->GetMethodID(threadCls, "getContextClassLoader", "()Ljava/lang/ClassLoader;"));
    if (ClearException(env) || !loader) {
        g_probe.detail = "no context class loader";
        return;
    }
    if (g_loader) env->DeleteGlobalRef(g_loader);  // the game may have set its own since the last try
    g_loader = env->NewGlobalRef(loader);

    // Try each naming scheme. Notch names are for 1.8.9 (ave = Minecraft, A() = getMinecraft()).
    if (jclass mc = LoadGameClass(env, "net.minecraft.client.Minecraft")) {
        if (TryStaticGetter(env, mc, "getMinecraft", "()Lnet/minecraft/client/Minecraft;")) {
            g_probe.naming = Naming::Mcp;
            g_probe.gotMinecraft = true;
        } else if (TryStaticGetter(env, mc, "func_71410_x", "()Lnet/minecraft/client/Minecraft;")) {
            g_probe.naming = Naming::McpSrg;
            g_probe.gotMinecraft = true;
        }
        env->DeleteLocalRef(mc);
    } else if (jclass ave = LoadGameClass(env, "ave")) {
        g_probe.naming = Naming::Notch;
        g_probe.gotMinecraft = TryStaticGetter(env, ave, "A", "()Lave;");
        env->DeleteLocalRef(ave);
    } else if (g_probe.launcher == Launcher::Lunar) {
        g_probe.naming = Naming::Lunar;  // net.minecraft.unmapped.C_########; needs the Lunar mapping table (M3)
    }

    g_probe.detail = g_probe.gotMinecraft ? "Minecraft instance found" : "Minecraft class or getter not resolved yet";
}
}  // namespace

void ProbeOnGameThread() {
    static ULONGLONG first = 0, last = 0;
    const ULONGLONG now = GetTickCount64();
    if (!g_vm || g_probe.gotMinecraft || (last && now - last < 1000)) return;
    if (!first) first = now;
    last = now;
    g_probe.probed = true;
    g_probe.tryingMs = now - first;

    JNIEnv* env = nullptr;
    if (g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_8) != JNI_OK) {
        g_probe.detail = "render thread isn't a Java thread";
        return;
    }
    // We're not inside a native method, so the JVM never frees our local refs: scope them ourselves.
    if (env->PushLocalFrame(64) != JNI_OK) return;
    ProbeImpl(env);
    env->PopLocalFrame(nullptr);
    static std::string logged;  // once, and again when something changes
    const std::string outcome = std::string(Name(g_probe.naming)) + g_probe.detail;
    if (outcome == logged) return;
    logged = outcome;
    GLOG("jvm probe: launcher=%s naming=%s %s", Name(g_probe.launcher), Name(g_probe.naming), g_probe.detail.c_str());
}

void Shutdown() {
    if (!g_vm || !g_loader) return;
    JNIEnv* env = nullptr;
    if (g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_8) == JNI_OK) env->DeleteGlobalRef(g_loader);
    g_loader = nullptr;
}

const ProbeResult& Probe() { return g_probe; }

JNIEnv* GameEnv() {
    JNIEnv* env = nullptr;
    if (!g_vm || g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_8) != JNI_OK) return nullptr;
    return env;
}

const char* Name(Launcher l) {
    switch (l) {
        case Launcher::Vanilla: return "Vanilla";
        case Launcher::OptiFine: return "OptiFine";
        case Launcher::Forge: return "Forge";
        case Launcher::Lunar: return "Lunar";
        case Launcher::Badlion: return "Badlion";
        default: return "Unknown";
    }
}

const char* Name(Naming n) {
    switch (n) {
        case Naming::Notch: return "Notch (obfuscated)";
        case Naming::McpSrg: return "MCP classes + SRG members";
        case Naming::Mcp: return "MCP";
        case Naming::Lunar: return "Lunar (unmapped)";
        default: return "Unknown";
    }
}

}  // namespace goose::jvm
