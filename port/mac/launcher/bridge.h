// The Mac-style launcher's (SwiftUI, port/mac/launcher) door into the shared launcher core
// (port/linux/launcher/core/launcher_core.h): plain C, so Swift imports it as is. State comes out as JSON
// (mu_get), actions go in as JSON (mu_do); the core keeps every rule, the Swift side only shows them.
// Everything except the wake callback runs on the main thread.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

int mu_run_cli(int argc, char** argv);          // --update / --play: the exit code, or -1 to open the window
void mu_init(int argc, char** argv);
void mu_set_wake(void (*wake)(void));           // called from worker threads
int mu_tick(void);                              // 1 when the game just closed (bring the window forward)
int mu_busy(void);                              // tick more often
void mu_shutdown(void);
int mu_exit_requested(void);
int mu_restart_requested(void);
void mu_restart_self(int argc, char** argv);
// Topics: "app" (takes one prompt), "app_snapshot" (leaves prompts pending), "lobby",
// "replays" (arg: {"filter","hide_short","sort"}), "stats", "mods", "friends", "whatsnew",
// "versions", "slippi". The caller frees the result with mu_free.
char* mu_get(const char* topic, const char* arg);
// {"op": ..., ...}: see bridge.cpp for the ops. Returns a JSON answer (often {}); free with mu_free.
char* mu_do(const char* json);
void mu_free(char* p);
// Room passwords: the window's prompt. Writes the password (UTF-8) into out, returns 0 for Cancel.
void mu_set_password_prompt(int (*prompt)(char* out, int capacity));

// The settings search (port/runtime/gx/settings_search.h, the game's and Windows' own): does every word of `query`
// match some word of `name` (a part, a typo, its letters in order, or a synonym)? 1 when it does.
int mu_settings_match(const char* query, const char* name);

#ifdef __cplusplus
}
#endif
