#pragma once
#include <string>

// Whether GitHub has a newer Gooseify. Asks once a game; nothing about the player is sent.
namespace goose::updates {

inline constexpr const wchar_t* kReleasesPage = L"https://github.com/G0Osey99/Gooseify-Overlay/releases";

// The tag of the newest release in GitHub's list that's newer than ours, or "". Betas are only offered to
// betas. ours is `git describe`: a build a few commits after a release is newer than it, and one that names
// no release can't be compared.
std::string Newer(const std::string& ours, const std::string& releasesJson);

// Asks GitHub. Blocking: worker threads only. "" if there's nothing newer; ok: whether GitHub answered.
std::string Fetch(bool* ok = nullptr);

// For the menu: asks once, in the background.
void Start();
void KeepChecking();  // for the launcher, now and then: asks again after a day, or in five minutes if GitHub didn't answer
void Stop();
std::string Found();  // the newer release's tag, once known

}  // namespace goose::updates
