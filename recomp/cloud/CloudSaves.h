// Taken from the owner's Generals port and adapted to Dawn of War's file names and profiles.
//
// Keeps one folder of saved games in step with a folder that iCloud syncs between devices.
//
// Rules: a save is never lost. If two devices made different saves with the same file name
// (such as an autosave), both are kept, one with a number added to its name. A save is deleted on other devices only when a device records that the player
// deleted exactly that version; a file that is just absent is never a reason to delete.
//
// Every cloud file sits directly in one folder, named
// "<player>~<game data>~skirmish~<save name>" and so on. There are no
// subfolders on purpose: when two devices create the same folder, iCloud renames one of them.
// A deletion is recorded as "<file name>.<hash>.deleted". iCloud delivers files in any
// order, so such a record counts whenever it arrives, even if the save was uploaded again.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

class CloudSaveSync
{
public:
	// The state file remembers what both sides held after the last sync.
	CloudSaveSync(std::filesystem::path local, std::filesystem::path cloud, std::filesystem::path state, std::string prefix);

	// Called for each cloud file; false means "not downloaded yet, leave it for the next round".
	std::function<bool(const std::filesystem::path &)> isReady;

	// Returns the number of files changed on either side. Unless 'final' is set, a save written
	// in the last few seconds is left alone, because the game may still be writing it.
	int sync(bool final);

private:
	struct Cached { std::filesystem::file_time_type time; std::uintmax_t size; std::string hash; };
	using Listing = std::map<std::string, std::string>; // file name -> content hash, "" = not usable now

	Listing list(const std::filesystem::path &dir, bool isCloud, bool final);
	std::string hashOf(const std::filesystem::path &file);
	std::string freeName(const std::string &name, const Listing &a, const Listing &b) const;
	std::filesystem::path cloudFile(const std::string &name) const { return m_cloud / (m_prefix + name); }
	void readState();
	void writeState() const;

	std::filesystem::path m_local, m_cloud, m_state;
	std::string m_prefix;
	std::set<std::string> m_deleted; // "<name>.<hash>" records seen in the cloud
	std::map<std::string, std::string> m_base;
	std::map<std::string, Cached> m_cache;
};

// Every folder with saved games on this device, and those of campaigns that so far exist only in the cloud. Players and
// campaigns are matched by name: the numbers in the game's folder names differ between devices.
struct CloudSaveFolder { std::filesystem::path local; std::string prefix; };
std::vector<CloudSaveFolder> CloudSaves_Folders(const std::filesystem::path &profiles, const std::filesystem::path &cloud);

bool CloudSaves_IsSave(const std::string &name);
// "~" separates the profile from the save name, so one inside a profile's name is written as %7E.
std::string CloudSaves_Prefix(const std::string &profile);
