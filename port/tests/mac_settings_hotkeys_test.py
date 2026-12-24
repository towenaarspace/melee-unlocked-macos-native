"""Compile the standalone Mac SDL shortcut route with counted window actions."""
from pathlib import Path
import unittest

import online_menu_test


class MacSettingsKeys(unittest.TestCase):
    def test_shortcuts_before_imgui(self):
        source = (Path(__file__).resolve().parents[1] / 'linux/window_sdl.inl').read_text()
        start = source.index('  // Escape must reach fullscreen handling')
        end = source.index('\n#endif\n  if (g_on_message', start)
        online_menu_test.OnlineMenuTest().compile_fixture('mac-settings-keys', r"""
#include <atomic>
#include <cassert>
enum { SDL_KEYDOWN, SDL_KEYUP, SDL_SCANCODE_RETURN, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_F12,
       SDL_SCANCODE_PERIOD, SDL_SCANCODE_COMMA, SDLK_PERIOD, SDLK_COMMA, SDLK_UNKNOWN };
enum { KMOD_GUI=3, KMOD_SHIFT=12, KMOD_ALT=48, KMOD_CTRL=192 };
struct Event {
  int type;
  struct { struct { int scancode, sym, mod; } keysym; bool repeat; } key;
};
bool fullscreen=true, g_escape_left_fullscreen=false, embedded=false;
std::atomic<bool> g_capturing{false}, g_escape_press{false}, g_settings_toggle{false};
namespace host { void log(const char*) {} }
namespace mac_embed { bool active() { return embedded; } }
namespace yougame { bool stdio_bridge() { return false; } }
namespace send_logs { int requests; void request() { ++requests; } }
bool window_is_fullscreen() { return fullscreen; }
void window_set_fullscreen(bool value) { fullscreen=value; }
int forwarded;
void route(const Event& e) {
""" + source[start:end] + r"""
  ++forwarded;
}
int main() {
  // Plain Escape reaches the ordinary settings/back route even in fullscreen.
  route({SDL_KEYDOWN,{{SDL_SCANCODE_ESCAPE,0,0},false}});
  assert(forwarded==1 && fullscreen);
  route({SDL_KEYDOWN,{{SDL_SCANCODE_ESCAPE,0,KMOD_SHIFT},false}});
  route({SDL_KEYDOWN,{{SDL_SCANCODE_ESCAPE,0,0},true}});
  route({SDL_KEYUP,{{SDL_SCANCODE_ESCAPE,0,0},false}});
  assert(forwarded==1 && !fullscreen && !g_escape_left_fullscreen);
  route({SDL_KEYDOWN,{{SDL_SCANCODE_RETURN,0,KMOD_ALT},false}});
  route({SDL_KEYDOWN,{{SDL_SCANCODE_RETURN,0,KMOD_ALT},true}});
  assert(fullscreen);
  route({SDL_KEYDOWN,{{SDL_SCANCODE_F12,0,KMOD_SHIFT},false}});
  assert(send_logs::requests==1);
  for (int cmd=1; cmd<=2; ++cmd) {
    route({SDL_KEYDOWN,{{SDL_SCANCODE_PERIOD,SDLK_PERIOD,cmd},false}});
    assert(g_settings_toggle.exchange(false));
    route({SDL_KEYDOWN,{{SDL_SCANCODE_PERIOD,SDLK_PERIOD,cmd},true}});
    assert(!g_settings_toggle.load());
    route({SDL_KEYDOWN,{{SDL_SCANCODE_COMMA,SDLK_COMMA,cmd},false}});
    assert(g_settings_toggle.exchange(false));
  }
  assert(forwarded==1);
  route({SDL_KEYDOWN,{{SDL_SCANCODE_COMMA,SDLK_COMMA,0},false}});
  route({SDL_KEYDOWN,{{SDL_SCANCODE_PERIOD,SDLK_PERIOD,KMOD_CTRL},false}});
  route({SDL_KEYDOWN,{{SDL_SCANCODE_PERIOD,SDLK_PERIOD,KMOD_GUI|KMOD_SHIFT},false}});
  g_capturing=true;
  route({SDL_KEYDOWN,{{SDL_SCANCODE_PERIOD,SDLK_PERIOD,KMOD_GUI},false}});
  assert(forwarded==5 && !g_settings_toggle.load());
  g_capturing=false;
  embedded=true;
  route({SDL_KEYDOWN,{{SDL_SCANCODE_PERIOD,SDLK_PERIOD,KMOD_GUI},false}});
  assert(g_escape_press.load() && !g_settings_toggle.load());
}
""")


if __name__ == '__main__':
    unittest.main()
