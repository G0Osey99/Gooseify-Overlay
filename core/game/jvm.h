#pragma once
#include <jni.h>

#include <string>

// JNI access to the running game. M1 only probes; M3 builds the mapping table on top.
namespace goose::jvm {

enum class Launcher { Unknown, Vanilla, OptiFine, Forge, Lunar, Badlion };
// Which names the game's classes and members use (see docs/SPEC.md).
enum class Naming { Unknown, Notch, McpSrg, Mcp, Lunar };

struct ProbeResult {
    bool vmFound = false;
    bool probed = false;
    Launcher launcher = Launcher::Unknown;
    Naming naming = Naming::Unknown;
    bool gotMinecraft = false;  // Minecraft.getMinecraft() returned an instance
    std::string detail;
};

// Finds the JavaVM. Any thread.
bool Init();
// Must run on the game's render thread: that's where the game's class loader is the context loader.
void ProbeOnGameThread();
void Shutdown();

const ProbeResult& Probe();
const char* Name(Launcher l);
const char* Name(Naming n);

// The JNIEnv of the calling thread if it is a Java thread (the game thread is), else null.
JNIEnv* GameEnv();

// Loads a class through the game's class loader (works when FindClass can't see it). Game thread only.
jclass LoadGameClass(JNIEnv* env, const char* dottedName);

}  // namespace goose::jvm
