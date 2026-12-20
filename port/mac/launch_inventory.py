"""Index the Windows commands and the Swift launcher equivalents.

Declaration sites include custom painted controls and their event handlers.
Only separately recorded detached actions are counted as runtime checks.
"""
import argparse
import csv
import re
from pathlib import Path
from collections import Counter

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--out', type=Path, default=root/'build-mac-logs')
parser.add_argument('--widgets', type=Path, help='Successful run_controls.py widgets log')
args = parser.parse_args()
out = args.out
out.mkdir(parents=True, exist_ok=True)
widgets = {}
if args.widgets:
    log = args.widgets.read_text()
    if not re.search(r'^TOTAL \d+ detached controls \d+ actions \d+ picker bindings 0 failures$', log, re.M):
        parser.error('The supplied widgets log is incomplete or failed.')
    for action, group, key in re.findall(r'^(PRESS|BIND) widget-(\d+)-(\S+) ', log, re.M):
        widgets[group, key] = 'Detached Swift picker binding' if action == 'BIND' else 'Detached AppKit target/action'
windows = (root/'port/app/launcher_hub.inl').read_text()
native = (root/'port/mac/launcher/SettingsWindow.swift').read_text()
swift = {}
for g, section, label, key, low, choices in re.findall(
        r'SettingRow\(group: (\d+), section: "(.*?)", label: "(.*?)", key: "(.*?)", initial: (.*?), choices: (.*?)\)', native):
    swift[g,key] = (label, tuple(map(int,re.findall(r'-?\d+',low))), section, re.findall(r'"([^"]*)"', choices))
results = Counter()
with (out/'settings.csv').open('w') as f:
    w = csv.writer(f)
    w.writerow(['Group','Windows label','Key','Windows default/min/max/step','Swift label','Swift default/min/max/step','Static check',
                'Swift control','Detached evidence','Windows section','Swift section',
                'Windows choices','Swift choices','Behavior note'])
    for group,section,label,key,rest in re.findall(r'\{(\d+),L"([^"]*)",L"([^"]*)","([^"]*)"([^}]*)\}',windows):
        vals = list(map(int,re.findall(r'-?\d+',rest.split('L"')[0])))
        limits = tuple(vals + [0,0,1,1][len(vals):])
        choices = re.findall(r'L"([^"]*)"', rest)
        choices = choices[0].split('|') if choices else []
        name,slimits,ssection,schoices = swift.get((group,key),('',(),'',[]))
        match = (label,limits,section,choices) == (name,slimits,ssection,schoices)
        state = 'missing' if not name else 'filtered' if key in ('!left','!pointer') else 'match' if match else 'different'
        note = {'lcancel_flash_mode':'Windows quick controls skip TE modes. Native picker lists all choices.',
                '!edition':'Mac labels a custom color separately.'}.get(key,'')
        results[state] += 1
        w.writerow([group,label,key,limits,name,slimits,state,
                    'Windows pointer only' if state == 'filtered' else 'SettingsWindow.swift',
                    widgets.get((group,key),''),section,ssection,' | '.join(choices),' | '.join(schoices),note])
print('Settings rows',dict(results))
if args.widgets and set(widgets) != {k for k in swift if k[1] not in ('!left','!pointer')}:
    parser.error('The detached widgets do not match the current settings table.')

def styles(path, scope):
    if path.name == 'Embed.swift':
        return []
    return ['Mac' if path.suffix == '.swift' else 'Windows']

scans = [
    (['port/app/launcher*.cpp','port/app/launcher*.inl'],
     r'\b(?:make|AppendMenuW?|CreateWindow(?:Ex)?W?|InsertMenuW?|button|checkbox|toggle|menu_item|hit|hits\.push_back|tracks\.push_back|frame_button|outline_button|picker_button|place_edit|radio|set_button)\s*\('),
    (['port/mac/launcher/*.swift'],
     r'\b(?:Button|Toggle|Menu|Picker|Slider|TextField|SecureField|Stepper|SettingRow|SettingsLink|Link|TextEditor|ColorPicker|DatePicker|CommandGroup|CommandMenu|NSMenuItem|onDrop|contextMenu|searchable|onSubmit|onKeyPress|keyboardShortcut|onTapGesture|gesture|ToolbarItem|NSColorPanel|NSOpenPanel|NSSavePanel|addButton|tool)\b')]
source = {style: [] for style in ('Windows','Mac')}
totals = Counter()
commands = {}
with (out/'controls.csv').open('w') as f:
    w = csv.writer(f)
    w.writerow(['Style','Source','Line','Declaration','Runtime check','Scope'])
    for patterns,expr in scans:
        for pat in patterns:
            for p in sorted(root.glob(pat)):
                scope = p.stem
                for i,line in enumerate(p.read_text(errors='replace').splitlines(),1):
                    code = re.split(r'(?<!:)//', line, maxsplit=1)[0].strip()
                    if not code: continue
                    owner = re.match(r'^(?:@MainActor )?(?:final )?(?:struct|class|enum)\s+(\w+)',code)
                    if owner and p.suffix == '.swift': scope = owner.group(1)
                    key = re.search(r'SettingRow\(group: (\d+),.*?key: "([^"]*)"', code)
                    if key and key[2] in ('!left', '!pointer'): continue
                    for style in styles(p,scope):
                        ref = f'{p.relative_to(root)}:{i}'
                        source[style].append((ref,code))
                        if style == 'Windows':
                            for name in re.findall(r'\b(?:ID|A)_[A-Z0-9_]*[A-Z0-9]\b',code):
                                if name not in commands or re.search(r'\bcase '+name+r'\s*:',code):
                                    commands[name] = ref
                        if re.search(expr,code):
                            evidence = widgets.get(key.groups(),'') if key else ''
                            w.writerow([style,str(p.relative_to(root)),i,code,evidence or 'source only',scope])
                            totals[style] += 1
print('Declaration and event sites by style',dict(totals))
print('Windows named commands',len(commands))

# Each named Windows action has a source anchor or a documented difference.
# The page-level rows in controls.csv cover controls without a named ID.
mapping = {}
def equivalent(ids, native, note=''):
    for cmd in ids.split():
        if cmd in mapping: raise ValueError('Duplicate command '+cmd)
        mapping[cmd] = (native, note)

equivalent('A_NAV', 'struct Sidebar')
equivalent('A_TOOL', 'struct LauncherCommands')
equivalent('A_ME', 'struct AccountCard')
equivalent('A_STATUS', 'struct StatusBar')
equivalent('A_BETA ID_BETA_SWITCH', 'struct PlayPage', 'Mac has one lobby with chat and parties. No switch or restart.')
equivalent('A_SB_DOWNLOADS ID_SB_DOWNLOADS', '"sb_downloads"')
equivalent('A_BUILD_MENU ID_VERSIONS', 'struct BuildPage')
equivalent('ID_UPDATE', '"update_press"')
equivalent('ID_THEME', 'LauncherColor')
equivalent('ID_LANGUAGE', '"language"')
equivalent('ID_BROWSE ID_ISO_EDIT', '"choose_disc"', 'Disc picker and drag-and-drop')
equivalent('A_PLAY_OFFLINE ID_PLAY', 'playMelee(')
equivalent('ID_SLIPPI_GET', '"Get Slippi Launcher"')
equivalent('A_RAIL_ART', 'struct RailPicture')
equivalent('ID_BUILD ID_LOG ID_WARM_CACHE', '', 'Windows legacy build tools only')
equivalent('ID_WII_SETUP', '', 'Windows Wii setup companion only')
equivalent('ID_TIMER ID_TIMER_STANDBY', '', 'Internal timer')
equivalent('A_PLAY_LISTED', '', 'Mac deliberately disallows downgrade to a listed older copy')
equivalent('A_SIGN_IN', '"yg_connect"')
equivalent('A_PLAY A_QUEUE', '"queue"')
equivalent('A_MY_MAIN', '"mains"')
equivalent('A_ELO', '"elo"')
equivalent('A_RAIL_TAB A_TAB_ONLINE A_TAB_FRIENDS', 'struct PlayersPane')
equivalent('A_TAB_ROOMS', 'struct RoomsTable')
equivalent('A_TAB_LIVE', 'struct SpectatePage')
equivalent('A_FILTER', 'static let filters =', 'Five match types and player name or code search')
equivalent('A_LIVE_ROW A_LIVE_WATCH A_WATCH', 'struct SpectatePage')
equivalent('A_PLAYER_WATCH A_WATCH_PLAYER', '"watch"')
equivalent('A_ADD_TYPED', '"friend"')
equivalent('A_PLAYER_MENU A_PMENU_ITEM', 'struct PlayerMenu')
equivalent('A_HUB', 'struct SettingsWindow')
equivalent('A_CREATE A_CR_STEP A_PUBLIC A_PRIVATE A_CR_CANCEL A_CR_GO', 'struct CreateRoomSheet')
equivalent('A_CODE_JOIN A_JOIN_CODE', '"join_text"')
equivalent('A_ROOM', '"room_join"')
equivalent('A_ROOM_COPY A_GAME_ROOM_COPY A_COPY_ROOM', 'CopyRoomButton')
equivalent('A_PARTY_INVITE A_ROOM_INVITE', '"party_invite"')
equivalent('A_PARTY_START A_ROOM_START', '"party_start"')
equivalent('A_ROOM_LEAVE A_LEAVE_ROOM', '"party_leave"')
equivalent('A_JOIN_PARTY', '"party_join"')
equivalent('A_INV_ACCEPT', 'respond(invite, accepting: true)')
equivalent('A_INV_DECLINE', 'respond(invite, accepting: false)')
equivalent('A_CHAT_TIMES', '"chattimes"')
equivalent('A_DM_STYLE', '"dmstyle"')
equivalent('A_CHAT_PARTY', '"party_chat"')
equivalent('A_CHAT_NEWEST', '"Newest"')
equivalent('A_CHAT_DELETE', '"chat_delete"')
equivalent('A_DM_ADD', '"friend"', 'From the corresponding player menu')
equivalent('A_DM_TAB A_DM_FOCUS', 'struct ChannelTab')
equivalent('A_DM_CLOSE', '"dm_close"')
equivalent('A_DM_DRAG', 'struct DockedWindow')
equivalent('A_DM_JOIN', '"party_code"')
equivalent('A_DM_PICK A_DM_PICK_ITEM', 'ChatPicker', 'Shared Windows emoji, fighter and emote picker')
equivalent('A_DM_SEND', '"dm_send"')
equivalent('A_MENTION', 'mentionSuggestions')
equivalent('A_MSG_CANCEL', 'struct Composer')
equivalent('A_MSG_MORE A_MSG_REPLY', 'struct LineMenu')
equivalent('A_MSG_TRANSLATE', 'translation.select(line', 'User-invoked macOS translation on one public message, excluding invites.')
equivalent('A_REACT_ADD A_REACT_CHIP A_REACT_LINE A_REACT_QUICK', '"chat_react"')
equivalent('A_SPLIT', 'VSplitView')
equivalent('A_CHAT_RAIL_KEEP A_CR_KEEP A_DM_PICK_KEEP A_PMENU_CLOSE A_PMENU_KEEP', '', 'Windows overlay event handling')
equivalent('ID_CANCEL ID_NOTE ID_SEND ID_SEND_LOGS', 'struct ReportPage')
equivalent('ID_MODS', 'struct ModsPage')
equivalent('ID_MOD_FOLDER', 'openModsFolder')
equivalent('ID_MOD_LINK', '"mod_link"')
equivalent('ID_MOD_RESCAN', '"mod_rescan"')
equivalent('ID_MOD_BUTTON ID_MOD_REMOVE ID_MOD_SKINS ID_MOD_TOGGLE ID_MOD_UPDATE', '"mod_press"')
equivalent('ID_REPLAY_HISTORY', '"Match history"')
equivalent('ID_REPLAY_ASPLAYED', '"replay_as_played"')
equivalent('ID_REPLAY_BROWSE', '"replay_browse"')
equivalent('ID_REPLAY_FOLDER', '"replay_folder"')
equivalent('ID_REPLAY_HIDESHORT', '"replay_hide_short"')
equivalent('ID_REPLAY_LIST', 'struct ReplaysPage')
equivalent('ID_REPLAY_LIVE', '"replay_live"')
for control in ('BACK','NEXT','PREV'):
    equivalent('ID_REPLAY_'+control,'struct ReplaysPage', 'Native navigation uses the list and sheets')
equivalent('ID_REPLAY_QUEUE', '"replay_queue"')
equivalent('ID_REPLAY_QUEUE_CLEAR', '"replay_queue_clear"')
equivalent('ID_REPLAY_REFRESH', '"replays_refresh"')
equivalent('ID_REPLAY_SAVE', '"save_replays"')
equivalent('ID_REPLAY_SEARCH', 'replayFilter')
equivalent('ID_REPLAY_SORT', '"replay_sort"')
equivalent('ID_REPLAY_WATCH', '"replay_watch"')

unresolved = []
with (out/'control-map.csv').open('w') as f:
    w = csv.writer(f)
    w.writerow(['Windows command','Windows','Mac','Difference or note'])
    for command,ref in sorted(commands.items()):
        if command not in mapping:
            unresolved.append(command)
        native,note = mapping.get(command, ('','Requires review'))
        cells = []
        for style,anchor in [('Mac',native)]:
            if not anchor:
                cells.append('')
                continue
            match = next((ref for ref,code in source[style] if anchor in code),None)
            if not match: unresolved.append(f'{command} {style} {anchor}')
            cells.append((match or 'No source match')+' '+anchor)
        w.writerow([command,ref,*cells,note])
if unresolved:
    print('Missing source references',unresolved)
    raise SystemExit(1)
if results['missing'] or results['different'] or not results['match']:
    raise SystemExit('Settings differ from the Windows table. Review settings.csv.')
