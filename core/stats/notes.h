#pragma once
#include <optional>
#include <string>
#include <vector>

#include "stats/hypixel.h"

// Your own notes on players: avoid, good teammate, or just some text. Kept in notes.json on this
// computer only, and shown as a tag from "You" next to the services' tags.
namespace goose::notes {

enum class Mark { None, Avoid, Good };

struct Note {
    std::string name;
    std::string uuid;  // undashed; "" until the player has been looked up. Notes follow name changes by it
    Mark mark = Mark::None;
    std::string text;
    long long at = 0;  // unix seconds of the last change
    bool nick = false;  // about a nick: it never belongs to an account, even one with that name
};

inline constexpr const char* kSource = "You";  // the tag's source

void Load();
// The note on this player. uuid: their account's, or "" if it isn't known. An account that took over
// a noted player's old name doesn't get the note. nicked: they're known to be a nick, so only notes that
// aren't about an account can match.
std::optional<Note> Find(const std::string& name, const std::string& uuid = {}, bool nicked = false);
// Adds or replaces the note on that player. One with no mark and no text removes it.
void Set(Note note);
void Remove(const Note& note);
// Newest first; the ones whose name or text contains `filter` (any case) if it isn't empty.
std::vector<Note> All(const std::string& filter = {});
size_t Count();
// Writes what Find learned, and tries again what couldn't be saved. Not from the game's thread: files can be slow.
void SaveLearned();
bool Unsaved();  // some change couldn't be saved yet; it's tried again every few seconds
void Flush();  // writes changes that couldn't be saved when they were made

std::string Export();  // as in notes.json
// Adds the notes in such a list: a player's newer note stays. How many were taken over, or -1 if it isn't a list.
int Import(const std::string& json);

stats::Tag AsTag(const Note& note);
// Puts the note's tag, if there is one, in front of the player's other tags.
void AddTag(stats::PlayerStats& s);
const stats::Tag* OwnTag(const stats::PlayerStats& s);  // the tag AddTag put there, or null

}  // namespace goose::notes
