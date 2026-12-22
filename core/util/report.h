#pragma once
#include <string>

// A crash report to paste into a GitHub issue. It's only ever copied, never sent anywhere. It holds what
// went wrong and what Gooseify ran in, and nothing about who was playing: no chat, players or API keys.
namespace goose::report {

// The parts of gooseify.log that matter, from the last two times it was loaded. Only kinds of lines known
// to be safe are taken.
std::string FromLog(const std::string& log);
// The top of Java's hs_err_pid file and the native stack. The rest of it lists the command line, which has
// the player's login in it.
std::string FromJava(const std::string& hsErr);
// Windows user names in paths, and anything shaped like a key or an account id, taken out.
std::string Redact(const std::string& text);
// The last "game folder: ..." in the log, or "".
std::string GameFolder(const std::string& log);

std::string Build(const std::string& version, const std::string& log, const std::string& hsErr);

// Reads the files and builds it. Safe while the game runs.
std::string Collect();

}  // namespace goose::report
