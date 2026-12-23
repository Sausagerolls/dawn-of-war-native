// Save syncing through iCloud on iPhone, iPad and Mac.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
// saves: the folder in DOW_SAVE_DIR. title: the name of the game's folders in it. Does nothing if the app was built without an iCloud container.
void cloud_start(const char *saves, const char *title);
void cloud_sync_now(void);           // when the app goes to the background and when the game ends
#ifdef __cplusplus
}
#endif
