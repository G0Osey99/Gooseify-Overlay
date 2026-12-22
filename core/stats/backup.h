#pragma once
#include <string>
#include <vector>

// Your notes and encounters in one file, in the backups folder next to config.json. Nothing is uploaded.
namespace goose::backup {

std::string Export();             // the file's name, or "" if it couldn't be written
std::vector<std::string> List();  // the files there, newest first
// Adds a backup to what's there now: of two notes on a player the newer stays, and a game that's in both
// histories counts once. Returns what to tell the user.
std::string Import(const std::string& file);
void OpenFolder();

}  // namespace goose::backup
