// c++ -std=c++20 -Irecomp/cloud recomp/cloud/CloudSaves.cpp recomp/tests/cloud_saves.cpp -o t && ./t
#include "CloudSaves.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unistd.h>
namespace fs = std::filesystem;
static fs::path root;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static void put(const fs::path &p, const std::string &text) { fs::create_directories(p.parent_path()); std::ofstream(p) << text; }
static std::string get(const fs::path &p) { std::ifstream in(p); std::stringstream s; s << in.rdbuf(); return s.str(); }
static int count(const fs::path &dir) { int n = 0; for (auto &e : fs::directory_iterator(dir)) n += e.path().extension() == ".sav"; return n; }

struct Device {
	fs::path save;
	CloudSaveSync sync;
	explicit Device(const char *name) : save(root / name / "Save"), sync(save, root / "cloud", root / name / "state", CloudSaves_Prefix("G")) { fs::create_directories(save); }
};
static void fresh() { fs::remove_all(root); fs::create_directories(root); }

int main()
{
	char dir[] = "/tmp/cloudsavesXXXXXX";
	root = mkdtemp(dir);

	{ fresh(); Device a("a"), b("b");                       // new save travels, then an update
	  put(a.save / "savegame0.sav", "one"); a.sync.sync(true); b.sync.sync(true);
	  CHECK(get(b.save / "savegame0.sav") == "one");
	  put(b.save / "savegame0.sav", "one, further"); b.sync.sync(true); a.sync.sync(true);
	  CHECK(get(a.save / "savegame0.sav") == "one, further"); CHECK(count(a.save) == 1);
	  CHECK(a.sync.sync(true) == 0 && b.sync.sync(true) == 0); }

	{ fresh(); Device a("a"), b("b");                       // same name, different saves: keep both
	  put(a.save / "savegame0.sav", "ipad"); put(b.save / "savegame0.sav", "mac");
	  a.sync.sync(true); b.sync.sync(true); a.sync.sync(true);
	  CHECK(count(a.save) == 2 && count(b.save) == 2);
	  CHECK(get(a.save / "savegame0.sav") == "ipad" && get(a.save / "savegame1.sav") == "mac");
	  CHECK(get(b.save / "savegame1.sav") == "mac"); }

	{ fresh(); Device a("a"), b("b");                       // both changed a synced save
	  put(a.save / "savegame0.sav", "start"); a.sync.sync(true); b.sync.sync(true);
	  put(a.save / "savegame0.sav", "a went on"); put(b.save / "savegame0.sav", "b went on too");
	  a.sync.sync(true); b.sync.sync(true); a.sync.sync(true);
	  CHECK(count(a.save) == 2 && count(b.save) == 2); }

	{ fresh(); Device a("a"), b("b");                       // a deletion travels
	  put(a.save / "savegame0.sav", "old"); a.sync.sync(true); b.sync.sync(true);
	  fs::remove(a.save / "savegame0.sav"); a.sync.sync(true); b.sync.sync(true); a.sync.sync(true);
	  CHECK(count(a.save) == 0 && count(b.save) == 0 && count(root / "cloud") == 0);
	  put(a.save / "savegame0.sav", "new"); a.sync.sync(true); b.sync.sync(true);
	  CHECK(get(b.save / "savegame0.sav") == "new"); }

	{ fresh(); Device a("a"), b("b");                       // the record arrives late, after a re-upload
	  put(a.save / "savegame0.sav", "old"); a.sync.sync(true); b.sync.sync(true);
	  fs::remove(a.save / "savegame0.sav"); a.sync.sync(true);
	  fs::path mark; for (auto &e : fs::directory_iterator(root / "cloud")) if (e.path().extension() == ".deleted") mark = e.path();
	  CHECK(!mark.empty()); fs::rename(mark, root / "held"); b.sync.sync(true);
	  CHECK(count(root / "cloud") == 1); fs::rename(root / "held", mark);
	  a.sync.sync(true); b.sync.sync(true); a.sync.sync(true); b.sync.sync(true);
	  CHECK(count(a.save) == 0 && count(b.save) == 0 && count(root / "cloud") == 0);
	  put(a.save / "savegame0.sav", "old"); a.sync.sync(true); b.sync.sync(true); // player puts it back
	  CHECK(count(a.save) == 1 && get(b.save / "savegame0.sav") == "old"); }

	{ fresh(); Device a("a");                               // another profile's saves are not touched
	  put(root / "cloud" / "G B~savegame0.sav", "zh"); a.sync.sync(true);
	  CHECK(count(a.save) == 0 && count(root / "cloud") == 1);
	  for (auto &e : fs::directory_iterator(root / "cloud")) CHECK(!e.is_directory()); }

	{ fresh(); Device a("a"), b("b");                       // deleted here, played on there: keep it
	  put(a.save / "savegame0.sav", "old"); a.sync.sync(true); b.sync.sync(true);
	  put(b.save / "savegame0.sav", "played on"); b.sync.sync(true);
	  fs::remove(a.save / "savegame0.sav"); a.sync.sync(true);
	  CHECK(get(a.save / "savegame0.sav") == "played on"); }

	{ fresh(); Device a("a");                               // empty cloud (other account) deletes nothing
	  put(a.save / "savegame0.sav", "mine"); a.sync.sync(true);
	  fs::remove_all(root / "cloud"); a.sync.sync(true);
	  CHECK(count(a.save) == 1 && count(root / "cloud") == 1); }

	{ fresh(); { Device a("a"); put(a.save / "savegame0.sav", "mine"); a.sync.sync(true); }
	  fs::remove_all(root / "a" / "Save");                    // reset install gets its saves back
	  CloudSaveSync again(root / "a" / "Save", root / "cloud", root / "a" / "state", CloudSaves_Prefix("G")); again.sync(true);
	  CHECK(get(root / "a" / "Save" / "savegame0.sav") == "mine" && count(root / "cloud") == 1); }

	{ fresh(); Device a("a"), b("b");                       // not downloaded yet: wait, change nothing
	  put(a.save / "savegame0.sav", "ipad"); a.sync.sync(true);
	  put(b.save / "savegame0.sav", "mac"); b.sync.isReady = [](const fs::path &) { return false; };
	  CHECK(b.sync.sync(true) == 0 && get(b.save / "savegame0.sav") == "mac");
	  put(b.save / "savegame5.sav", "fresh"); CHECK(b.sync.sync(false) == 0); // still settling
	  put(root / "cloud" / ".G~savegame7.sav.icloud", "x"); fs::remove(b.save / "savegame5.sav");
	  put(b.save / "savegame7.sav", "local seven"); CHECK(b.sync.sync(true) == 0); }

	{ fresh(); Device a("a"), b("b");                       // campaign records: the one with more missions wins on both sides
	  put(a.save / "campaignstate.lua", "one"); put(b.save / "campaignstate.lua", "one two three");
	  a.sync.sync(true); b.sync.sync(true); a.sync.sync(true);
	  CHECK(get(a.save / "campaignstate.lua") == "one two three" && get(b.save / "campaignstate.lua") == "one two three");
	  CHECK(get(b.save / "campaignstate.before-sync") == "one"); }

	{ fresh(); auto name = [](const fs::path &p, const char *text) { std::string raw = "\xff\xfe"; for (; *text; ++text) { raw += *text; raw += '\0'; } put(p, raw); };
	  auto all = [](const char *device) { for (auto &f : CloudSaves_Folders(root / device / "Profiles", root / "cloud")) { fs::create_directories(root / device / "states"); CloudSaveSync(f.local, root / "cloud", root / device / "states" / f.prefix, f.prefix).sync(true); } };
	  // The same player and campaigns under different numbers on two devices.
	  name(root / "a/Profiles/Profile1/name.dat", "Jake"); name(root / "b/Profiles/Profile1/name.dat", "Other"); name(root / "b/Profiles/Profile2/name.dat", "Jake");
	  fs::path a = root / "a/Profiles/Profile1/WXP", b = root / "b/Profiles/Profile2/wxp"; fs::create_directories(root / "b/Profiles/Profile1/wxp");
	  put(a / "singleplayer/campaign/state1/campaignstate.lua", "campaignid = \"wxp_order\"\n"); put(a / "singleplayer/campaign/state1/savegame0.sav", "order");
	  put(a / "Multiplayer/SaveGames/savegame0.sav", "skirmish"); put(a / "Singleplayer/SaveGames/savegame0.sav", "map");
	  put(b / "singleplayer/campaign/state1/campaignstate.lua", "campaignid = \"wxp_disorder\"\n");
	  all("a"); all("b"); all("a"); all("b");
	  CHECK(get(b / "singleplayer/campaign/state2/savegame0.sav") == "order" && get(b / "singleplayer/campaign/state2/campaignstate.lua") == "campaignid = \"wxp_order\"\n");
	  CHECK(get(a / "singleplayer/campaign/state2/campaignstate.lua") == "campaignid = \"wxp_disorder\"\n");
	  CHECK(!fs::exists(b / "singleplayer/campaign/state1/savegame0.sav") && !fs::exists(b / "singleplayer/campaign/state3"));
	  CHECK(get(b / "Multiplayer/SaveGames/savegame0.sav") == "skirmish"); int maps = 0; for (auto &e : fs::recursive_directory_iterator(b)) maps += e.is_regular_file() && get(e.path()) == "map"; CHECK(maps == 1);
	  for (auto &e : fs::recursive_directory_iterator(root / "b/Profiles/Profile1")) CHECK(e.path().extension() != ".sav"); }

	CHECK(CloudSaves_IsSave("savegame0.sav") && CloudSaves_IsSave("a.SAV") && CloudSaves_IsSave("campaignstate.lua"));
	CHECK(!CloudSaves_IsSave("temp.rec") && !CloudSaves_IsSave("._a.sav") && !CloudSaves_IsSave(".sav") && !CloudSaves_IsSave("playercfg.lua"));
	CHECK(CloudSaves_Prefix("a~b") != CloudSaves_Prefix("a") + "b~" && CloudSaves_Prefix("a~b").find("a~") != 0);

	fs::remove_all(root);
	printf(failures ? "%d failed\n" : "all cloud save tests passed\n", failures);
	return failures != 0;
}
