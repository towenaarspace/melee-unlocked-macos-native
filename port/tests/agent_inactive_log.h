// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdlib>
#include <string>

inline std::string inactive_log(bool bridge = false) {
#ifdef YOUGAME_AGENT_TEST_HOOK
  const char* flag = std::getenv("YOUGAME_AGENT_COPY");
  return std::string("agent-test.json not looked for: ") +
         (bridge ? "YOUGAME_DATA is empty" : "no YouGame bridge or launcher") +
         (flag && *flag ? " (YOUGAME_AGENT_COPY set)" : " (YOUGAME_AGENT_COPY not set)");
#else
  (void)bridge;
  return {};
#endif
}
