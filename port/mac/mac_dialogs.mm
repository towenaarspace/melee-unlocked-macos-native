// Native macOS file and folder pickers for the launcher (mac_dialogs.h).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "mac_dialogs.h"
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <sstream>

namespace mac_dialogs {
namespace {
std::string run(NSOpenPanel* panel) {
  __block std::string chosen;
  void (^show)(void) = ^{
    [NSApp activateIgnoringOtherApps:YES];
    if ([panel runModal] == NSModalResponseOK && panel.URLs.count > 0)
      chosen = panel.URLs.firstObject.path.fileSystemRepresentation;
  };
  if ([NSThread isMainThread]) show();
  else dispatch_sync(dispatch_get_main_queue(), show);
  return chosen;
}
}  // namespace

std::string choose_file(const std::string& title, const std::string& patterns) {
  NSOpenPanel* panel = [NSOpenPanel openPanel];
  panel.message = [NSString stringWithUTF8String:title.c_str()];
  panel.canChooseFiles = YES;
  panel.canChooseDirectories = NO;
  panel.allowsMultipleSelection = NO;
  // "*.iso *.gcm" -> iso, gcm. A disc image has no system type, so the extensions are matched as given.
  NSMutableArray<UTType*>* types = [NSMutableArray array];
  std::istringstream words(patterns);
  for (std::string word; words >> word;) {
    const auto dot = word.rfind('.');
    if (dot == std::string::npos || word.find('*') == std::string::npos) continue;
    NSString* ext = [NSString stringWithUTF8String:word.substr(dot + 1).c_str()];
    if (UTType* type = [UTType typeWithFilenameExtension:ext]) [types addObject:type];
  }
  if (types.count) panel.allowedContentTypes = types;
  return run(panel);
}

std::string choose_folder(const std::string& title) {
  NSOpenPanel* panel = [NSOpenPanel openPanel];
  panel.message = [NSString stringWithUTF8String:title.c_str()];
  panel.canChooseFiles = NO;
  panel.canChooseDirectories = YES;
  panel.canCreateDirectories = YES;
  panel.allowsMultipleSelection = NO;
  return run(panel);
}
}  // namespace mac_dialogs
