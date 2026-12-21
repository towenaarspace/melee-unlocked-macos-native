// SPDX-License-Identifier: GPL-2.0-or-later
// Full-client settings and YouGame pages. Both launcher looks use the same actions.
namespace hub {
namespace yg = launcher::yglobby;
namespace skin = launcher::skin;
using W = std::wstring;
HWND page=nullptr, search=nullptr, panel=nullptr;
// tyler631 12-14: Leaderboard opened this page on the sidebar's press and the same click's release then clicked a row
// here. A release counts only after a press on this page. The game's settings panel (another process) gets the keys:
// its input is joined to this thread while it is shown (its Search all settings box took no typing).
bool pressed_here=false; DWORD joined_thread=0;
void join_panel_input(HWND p){
  const DWORD t=p?GetWindowThreadProcessId(p,nullptr):0;
  if(t==joined_thread)return;
  if(joined_thread)AttachThreadInput(GetCurrentThreadId(),joined_thread,FALSE);
  joined_thread=0;
  if(t&&t!=GetCurrentThreadId()&&AttachThreadInput(GetCurrentThreadId(),t,TRUE))joined_thread=t;
}
HFONT font=nullptr;
int category=0, scroll=0, limit=0, hot=-1;
bool waiting=false, friends_only=false;
ULONGLONG deadline=0;
W message;
struct Row {
  int group;
  const wchar_t* section;
  const wchar_t* label;
  const char* key;
  int initial=0, min=0, max=1, step=1;
  const wchar_t* choices=nullptr;
};
const wchar_t* tabs[]={L"Game",L"Video",L"Controls",L"Audio & voice",L"Practice",L"Social",L"Rulesets",L"Friends",L"Match history",L"Notifications",L"Leaderboard",L"Launcher",L"All settings"};
const Row rows[]={
 {0,L"Game",L"Unlock all","unlock_all",1},
 {0,L"Game",L"Results screen","results_screen",1},
 {0,L"Game",L"Freeze Final Destination","freeze_fd"},
 {0,L"Game",L"PAL stock icons","palstockicons"},
 {0,L"Input delay",L"Automatic online delay","onlinedelayauto"},
 {0,L"Input delay",L"Online frames","onlinedelay",2,1,9},
 {0,L"Input delay",L"Early inputs","early_inputs3",1},
 {0,L"Input delay",L"Offline delay","offline_delay"},
 {0,L"Input delay",L"Delay in frames","offline_delay_frames",2,1,9},
 {0,L"Feedback",L"L-cancel flash","lcancel_flash_mode",0,0,6,1,L"Off|Miss red|TE miss|TE success|TE both|Success green|Red + green"},
 {0,L"Feedback",L"L-cancel indicator","lcancelindicator"},
 {0,L"Feedback",L"Disable screen shake","noscreenshake"},
 {0,L"Feedback",L"Screen shake %","screenshake",100,0,200,5},
 {0,L"Replays",L"Slippi spectator server","slippi_spectator",1},
 {0,L"Replays",L"Record voice in replays","voice_record_replays"},
 {1,L"Display",L"Fullscreen","fullscreen"},
 {1,L"Display",L"Widescreen","widescreen"},
 {1,L"Display",L"Show FPS","showfps"},
 {1,L"Display",L"Show FPS on YouGame","showfps_yougame2"},
 {1,L"Statistics",L"Show ping","showping",1},
 {1,L"Statistics",L"Live ping","liveping"},
 {1,L"Statistics",L"Show clock","showclock"},
 {1,L"Statistics",L"Video memory","showvram"},
 {1,L"Statistics",L"Network overlay","netoverlay"},
 {1,L"HUD",L"Stock size %","stockhudscale",100,75,175,5},
 {1,L"HUD",L"Damage size %","damagehudscale",100,75,175,5},
 {1,L"High dynamic range",L"HDR output","hdroutput"},
 {1,L"High dynamic range",L"Paper white","hdrpaperwhite",200,80,500,10},
 {1,L"High dynamic range",L"Peak brightness","hdrpeak",0,0,10000,100},
 {1,L"Visibility",L"Hide KO explosions","hide_ko_explosions"},
 {1,L"Visibility",L"Hide HUD emblems","hide_hud_emblems"},
 {1,L"Visibility",L"Hide percentages","hide_percents"},
 {1,L"Lighting",L"Reflection strength","rtxreflstrength",100,0,200,5},
 {1,L"Lighting",L"Shadow strength","rtxshadowstrength",100,0,200,5},
 {1,L"Lighting",L"Bounce strength","rtxbouncestrength",100,0,200,5},
 {2,L"Controller",L"Disable tap jump","tapjumpoff"},
 {2,L"Controller",L"Rumble","rumble",1},
 {2,L"Controller",L"Stick modifier %","stick_modifier_percent",50,10,100,5},
 {2,L"C-stick",L"Tilt stick","tiltstick"},
 {2,L"C-stick",L"Tilt dash attack","tiltdash",1},
 {2,L"C-stick",L"Tilt item throws","tiltitem"},
 {2,L"Timing",L"Early inputs","early_inputs3",1},
 {2,L"Timing",L"Automatic L-cancel","autolcancel"},
 {3,L"Audio",L"Master volume","volume",70,0,100,5},
 {3,L"Audio",L"Music volume","music",100,0,100,5},
 {3,L"Audio",L"Mute character voices","mute_voices"},
 {3,L"Audio",L"Music packs","musicpacks",1},
 {3,L"Audio",L"Audio buffer (ms)","audio_buffer_ms",40,5,120,5},
 {3,L"Voice chat",L"Microphone","voice_mode",0,0,1,1,L"Push to talk|Open mic"},
 {3,L"Voice chat",L"Open mic threshold","voice_threshold",35,0,100,5},
 {3,L"Voice chat",L"D-pad down to talk","voice_dpad_down",1},
 {3,L"Voice chat",L"Enable voice chat","voice_enabled"},
 {3,L"Voice chat",L"Mute microphone","voice_muted"},
 {3,L"Voice chat",L"Microphone gain","voice_gain",100,0,400,5},
 {3,L"Voice chat",L"Voice volume","voice_volume",100,0,200,5},
 {3,L"Voice chat",L"Proximity audio","voice_proximity",1},
 {3,L"Voice indicators",L"Talking fighter icon","voice_talk_icons",1},
 {3,L"Voice indicators",L"Room door icons","voice_door_icons",0,0,2,1,L"Badge|Alt|Off"},
 {4,L"Training",L"Training HUD","training_hud",1},
 {4,L"Training",L"20XX CPU","cpu_20xx"},
 {4,L"Training",L"Practice D-pad","practicedpad",1},
 {4,L"Lab",L"Attack hitboxes","arcade_hitboxes"},
 {4,L"Lab",L"Projectile hitboxes","arcade_projectile_hitboxes"},
 {4,L"Lab",L"Hitboxes behind fighters","arcade_hitboxes_behind"},
 {4,L"Lab",L"Combo counter","arcade_combo_counter"},
 {4,L"Lab",L"2D camera","arcade_camera_2d"},
 {4,L"CPU behavior",L"No taunts","cpu_notaunt"},
 {4,L"CPU behavior",L"L-cancel","cpu_lcancel"},
 {4,L"CPU behavior",L"No rapid jab","cpu_nojab"},
 {4,L"CPU behavior",L"No transformations","cpu_notransform"},
 {5,L"Chat",L"Chat access","chat_mode",0,0,2,1,L"Everyone|Friends + room|Off"},
 {5,L"Chat",L"Public chat in matches","chat_public_in_game",1},
 {5,L"Chat",L"Filter words","chat_hide_words",1},
 {5,L"Chat",L"Timestamps","chat_time",1,0,2,1,L"Off|Minutes|Seconds"},
 {5,L"Chat",L"Message size","chat_feed_size",1,0,2,1,L"Small|Normal|Large"},
 {5,L"Chat",L"Controller keyboard","chat_pad_layout",0,0,1,1,L"Wheel|Grid"},
 {5,L"Chat",L"In-match feed","chat_feed_scope",1,0,2,1,L"Match|+ Friends|Everything"},
 {5,L"Overlays",L"Chat on character select","chat_css_show",1},
 {5,L"Overlays",L"Hide all chat HUD","chat_hud_all"},
 {5,L"Overlays",L"Chat panel","chat_hud_chat",1},
 {5,L"Overlays",L"Players","chat_hud_players",1},
 {5,L"Overlays",L"Party","chat_hud_party",1},
 {5,L"Overlays",L"Room seats","chat_room_seats",0},
 {6,L"Room",L"Privacy","@privacy",0,0,2,1,L"Public|Friends|Private"},
 {6,L"Room",L"Player limit","@size",6,2,6},
 {6,L"Rules",L"Mode","@mode",0,0,1,1,L"Free-for-all|Teams"},
 {6,L"Rules",L"Stocks","@stocks",4,1,99},
 {6,L"Rules",L"Items","@items",0,0,5,1,L"Off|Very low|Low|Medium|High|Very high"},
 {11,L"Appearance",L"Launcher palette","!edition",1,0,3,1,L"Melee Blue|Orchid|Slate|Classic"},
 {11,L"Appearance",L"Pointer","!pointer",0,0,2,1,L"3D hand|Flat hand|Windows"},
 {11,L"Appearance",L"Left-handed pointer","!left"},
 {11,L"Players",L"Show rating","!elo"},
 {11,L"Chat",L"Message timestamps","!times"},
 {11,L"Chat",L"Direct messages","!dm",0,0,1,1,L"Windows|Side panel"},
 {11,L"Chat",L"Hide public chat","@public"},
 {11,L"Chat",L"Mute chat badges","@chat"},
 {9,L"Launcher",L"Hide public chat","@public"},
 {9,L"Launcher",L"Mute chat badges","@chat"},
 {9,L"Launcher",L"Mute invite banners","@invites"},
 {9,L"In game",L"Chat access","chat_mode",0,0,2,1,L"Everyone|Friends + room|Off"},
 {9,L"In game",L"Public chat in matches","chat_public_in_game",1},
 {9,L"Voice chat",L"Enable voice chat","voice_enabled"},
 {9,L"Voice chat",L"Mute microphone","voice_muted"},
 {9,L"Voice chat",L"Voice volume","voice_volume",100,0,200,5}
};
std::map<std::string,int> values;
std::filesystem::path file(bool local) {
  return std::filesystem::u8path(local?g_dir+"\\launcher-social.ini":settings_ini_path());
}
void load() {
  values.clear();
  for(const auto& row:rows) values[row.key]=row.initial;
  for(bool local:{false,true}) {
    std::ifstream f(file(local));
    for(std::string line;std::getline(f,line);) {
      std::istringstream is(line); std::string key; int v;
      if(is>>key>>v && values.count(key) && (key[0]=='@')==local) values[key]=v;
    }
  }
  for(const auto& row:rows) values[row.key]=std::clamp(values[row.key],row.min,row.max);
  values["!edition"]=skin::edition;
  values["!pointer"]=launcher::melee_look::pointer();
  values["!left"]=launcher::melee_look::pointer_left();
  values["!elo"]=yg::elo();values["!times"]=skin::chat_times();values["!dm"]=yg::dm_style();
  skin::hide_public=values["@public"]!=0;
  skin::saved_privacy=values["@privacy"];skin::saved_size=values["@size"];
  skin::saved_mode=values["@mode"];skin::saved_stocks=values["@stocks"];skin::saved_items=values["@items"];
  skin::mute_chat=values["@chat"]!=0;
  skin::mute_invites=values["@invites"]!=0;
}
bool put(const std::map<std::string,int>& changes) {
  if(changes.empty()) return false;
  if(changes.begin()->first[0]=='!'){
    const auto& change=*changes.begin();
    values[change.first]=change.second;
    if(change.first=="!edition"){
      skin::edition=change.second;
      g_skin_color_saved=false;
      g_skin_color=edition_color();
      skin::set_color(g_skin_color.load());
    }
    launcher::melee_look::set_pointer(values["!pointer"],values["!left"]!=0);
    skin::set_chat_times(values["!times"]!=0); yg::set_dm_style(values["!dm"]);yg::set_elo(values["!elo"]!=0);
    save_ini();skin::repaint();message=L"Saved";return true;
  }
  const bool local=changes.begin()->first[0]=='@';
  if(!local && (g_playing || running_game_window() || panel)) {message=L"Close the game before editing its settings.";return false;}
  const auto path=file(local);
  auto tmp=path; tmp+=L".preview-"+std::to_wstring(GetCurrentProcessId());
  std::error_code ec;
  const bool exists=std::filesystem::exists(path,ec);
  if(ec) return false;
  std::ifstream input(path,std::ios::binary);
  if(exists && !input) return false;
  std::ofstream output(tmp,std::ios::binary|std::ios::trunc);
  for(std::string line;std::getline(input,line);) {
    std::istringstream is(line); std::string key; is>>key;
    if(!changes.count(key)) output<<line<<"\n";
  }
  for(const auto& change:changes) output<<change.first<<" "<<change.second<<"\r\n";
  output.close();
  bool good=!input.bad() && output.good(); input.close();
  if(!good || !MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(tmp.c_str()); return false;
  }
  load(); skin::repaint(); message=local?L"Saved":L"Saved for your next game"; return true;
}
struct Hit { RECT rect; std::function<void()> action; };
std::vector<Hit> hits;
struct Track { RECT rect; Row row; };
std::vector<Track> tracks;
int dragging=-1,drag_value=0;
void track_value(const Track& track,int x) {
  const Row& r=track.row;
  const int width=std::max(1L,track.rect.right-track.rect.left-1);
  int offset=std::clamp(x-(int)track.rect.left,0,width);
  drag_value=std::clamp(r.min+((offset*(r.max-r.min)+width*r.step/2)/(width*r.step))*r.step,r.min,r.max);
}
void repaint(){if(page) InvalidateRect(page,nullptr,FALSE);}
void resize(){
  if(!page)return;
  RECT c{}; GetClientRect(g_main,&c);
  if(search) MoveWindow(search,S(22),S(21),S(c.right<S(920)?114:150),S(19),TRUE);
  SetWindowPos(page,HWND_TOP,0,0,c.right,c.bottom,SWP_NOACTIVATE);
  if(panel && IsWindow(panel)) MoveWindow(panel,0,S(54),c.right,std::max(1L,c.bottom-S(54)),TRUE);
}
void close(){
  if(waiting){waiting=false;settings_standby_stop();}
  if(panel && IsWindow(panel)) {PostMessageW(panel,WM_CLOSE,0,0);return;}
  DestroyWindow(page);
}
void advanced(const std::string& tab);
void choose(int n){
  if(n==6)n=0;   // Rulesets is gone (owner 12-14: its Create room button made rooms by accident): never opened
  if(n==7||n==8||n==10)yg::game_wants_view();
  if(n==8)yg::refresh_history();
  category=n; scroll=0; hot=-1; message.clear(); SetWindowTextW(search,L"");
  ShowWindow(search,SW_SHOWNA); SendMessageW(search,EM_SETCUEBANNER,TRUE,(LPARAM)(n==7||n==10?L"Name or code":L"Search settings"));
  repaint();
}
void open(int n);


void draw(HWND w,HDC dc){
  RECT c{}; GetClientRect(w,&c);
  int width=MulDiv(c.right,96,g_dpi), height=MulDiv(c.bottom,96,g_dpi);
  const bool classic=!skin::shown();
  auto p=skin::look();
  if(classic){p.page=C_CONTENT_TOP;p.raised=C_NAV_ON;p.line=C_FIELD_BORDER;p.accent=C_ACC_HI;}
  const COLORREF surface=classic?C_FIELD:lerp(p.page,RGB(0,0,0),27,100);
  const COLORREF ink=RGB(246,244,251), muted=RGB(182,180,200);
  int nav=width<920?158:194, left=nav+24, right=width-30;
  hits.clear();tracks.clear();
  auto rect=[](int x,int y,int a,int b){return RECT{S(x),S(y),S(x+a),S(y+b)};};
  auto box=[&](int x,int y,int a,int b,COLORREF color,int radius=0,COLORREF edge=CLR_INVALID) {
    RECT r=rect(x,y,a,b); HBRUSH brush=CreateSolidBrush(color);
    HPEN pen=CreatePen(PS_SOLID,1,edge==CLR_INVALID?color:edge);
    auto old=SelectObject(dc,brush), prev=SelectObject(dc,pen);
    RoundRect(dc,r.left,r.top,r.right,r.bottom,S(radius*2),S(radius*2));
    SelectObject(dc,prev);SelectObject(dc,old);DeleteObject(brush);DeleteObject(pen);
  };
  auto label=[&](W s,int x,int y,int a,COLORREF color,int size=17){
    if(a>0) skin::melee_text(dc,w,s,S(x),S(y),size,color,S(a));
  };
  auto detail_text=[&](W s,int x,int y,int a,COLORREF color) {
    RECT rc=rect(x,y,a,19);auto old=SelectObject(dc,font); SetBkMode(dc,TRANSPARENT);SetTextColor(dc,color);
    DrawTextW(dc,s.c_str(),-1,&rc,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);
  };
  auto button=[&](W title,int x,int y,int a,std::function<void()> run,bool selected=false){
    auto r=rect(x,y,a,32);
    bool hover=hot==(int)hits.size();
    hits.push_back({r,run});
    if(classic && selected) {
      if(!launcher::melee_look::button(dc,r,C_PLAY_HI,C_PLAY_LO,C_BTN_BORDER,true))box(x,y,a,32,C_BTN,6,C_ACC_HI);
      label(title,x+11,y+9,a-16,C_PLAY_TEXT,17);
    }
    else {
      box(x,y,a,32,hover||selected?p.raised:surface,7,selected?p.accent:hover?p.line:surface);
      label(title,x+11,y+9,a-16,selected||hover?ink:muted,16);
    }
  };
  box(0,0,width+1,height+1,p.page);
  if(panel||waiting){
    label(L"All settings",20,15,250,ink,26);
    button(L"Back",width-100,10,80,[]{close();},true);
    if(waiting) label(L"Loading game controls...",30,92,width-60,muted);
    return;
  }
  box(0,0,nav,height,surface);box(nav-1,0,1,height,p.line);
  box(12,14,nav-24,33,p.page,7,p.line);
  // Rulesets (6) is not in the list (owner 12-14: unfinished, it looked like Create room); 12 entries shown.
  int dy=std::min(39,std::max(31,(height-64)/12));
  for(int i=0,slot=0;i<13;i++){
    if(i==6)continue;
    const int y=56+(slot++)*dy;
    if(hot==(int)hits.size()||category==i) {
      box(10,y,nav-20,32,p.raised,7);
      box(10,y+6,3,20,p.accent,1);
    }
    hits.push_back({rect(10,y,nav-20,32),[i]{if(i==12)advanced("");else choose(i);}});
    skin::nav_icon(dc,w,i,S(21),S(y+8),category==i?p.accent:muted);
    label(tabs[i],46,y+9,nav-57,category==i?ink:muted,17);
  }
  if(height>56+12*dy+55) {
    detail_text(L"MELEE UNLOCKED",19,height-54,nav-24,muted);
    detail_text((classic || skin::edition==3)?L"Classic":skin::edition==1?L"Orchid":skin::edition==2?L"Slate":L"Melee Blue",19,height-34,nav-24,p.accent);
  }
  wchar_t q[128]={}; GetWindowTextW(search,q,128);
  bool people=category==7||category==10, find=*q&&!people;
  auto matches=[&](const W& s){return !*q || FindStringOrdinal(FIND_FROMSTART,s.c_str(),-1,q,-1,TRUE)>=0;};
  label(find?L"Search settings":tabs[category],left,19,right-left-100,ink,30);
  button(L"Close",right-77,14,77,[]{close();});
  box(left,56,right-left,1,p.line);
  int top=70,bottom=height-42;
  if(!people && category!=8 && category!=6 && category!=11) {
    const char* more[]={"game","video","controls","audio","game","game","","","","audio",""};
    std::string tab=more[category];
    button(find?L"All settings":L"More options",right-224,14,137,[tab,find]{advanced(find?"":tab);},true);
  }
  if(category==10){
    button(L"All",right-273,14,64,[]{friends_only=false;scroll=0;},!friends_only);
    button(L"Friends",right-202,14,100,[]{friends_only=true;scroll=0;},friends_only);
  }
  int save=SaveDC(dc); IntersectClipRect(dc,S(left),S(top),S(right),S(bottom));
  int y=top-scroll;
  if(!find && (people||category==8)) {
    auto data=yg::current();
    auto isfriend=[&](const W& u){for(auto& pl:data.players) if(!u.empty() && !_wcsicmp(u.c_str(),pl.code.c_str()))return pl.friend_||pl.link==1;return false;};
    const int span=right-left;
    auto line=[&](W name,W detail,W stat,COLORREF color,int rating=-2){
      box(left,y,span,54,surface,7);
      if(rating!=-2) yg::draw_badge(dc,rating,S(left+12),S(y+10),S(34));
      int x=left+(rating==-2?16:57);
      const int available=right-x-(stat.empty()?12:170);
      label(name,x,y+9,available,color,19);detail_text(detail,x,y+29,available,muted);
      label(stat,right-166,y+17,156,ink,17); y+=57;
    };
    if(category==8){
      // Owner 12-14 ("the match history looks really bad"): a summary, then one tidy row a result: a colour bar,
      // Victory or Defeat, the time in this PC's own clock, the rating and its change in green or red; and the way
      // to your replays of the same games.
      const COLORREF win=p.ok, loss=RGB(255,112,124);
      int wins=0,losses=0,net=0; for(auto& r:data.results){wins+=r.result==L"win";losses+=r.result==L"loss";if(r.change!=INT_MIN)net+=r.change;}
      if(!data.results.empty()){
        label(L"Ranked singles",left,y,200,ink,20);
        W sum=std::to_wstring(wins)+L"W  "+std::to_wstring(losses)+L"L   "+(net>0?L"+":L"")+std::to_wstring(net)+L" over the last "+std::to_wstring(data.results.size());
        detail_text(sum,left+170,y+2,right-left-330,muted);
      }
      button(L"Open my replays",right-150,y-4,150,[]{close();select_tab(3);});
      y+=40;
      auto local_time=[](const W& at)->W{   // "2026-12-11 00:52" (UTC) -> "Dec 11, 5:52 PM" here
        int Y=0,M=0,D=0,h=0,m=0; if(swscanf(at.c_str(),L"%d-%d-%d%*[ T]%d:%d",&Y,&M,&D,&h,&m)<5)return at;
        std::tm u{}; u.tm_year=Y-1900;u.tm_mon=M-1;u.tm_mday=D;u.tm_hour=h;u.tm_min=m;
        const std::time_t t=_mkgmtime(&u); if(t<0)return at;
        std::tm l{}; localtime_s(&l,&t);
        static const wchar_t* mon[]={L"Jan",L"Feb",L"Mar",L"Apr",L"May",L"Jun",L"Jul",L"Aug",L"Sep",L"Oct",L"Nov",L"Dec"};
        wchar_t b[48]; std::swprintf(b,48,L"%s %d, %d:%02d %s",mon[l.tm_mon],l.tm_mday,l.tm_hour%12?l.tm_hour%12:12,l.tm_min,l.tm_hour<12?L"AM":L"PM");
        return b;
      };
      for(auto& r:data.results) {
        const bool w=r.result==L"win", lo=r.result==L"loss";
        const COLORREF c=w?win:lo?loss:muted;
        if(y+44>=top && y<=bottom){
          box(left,y,span,44,surface,8);
          box(left,y,4,44,c,2);
          label(w?L"Victory":lo?L"Defeat":L"Draw",left+18,y+12,120,c,18);
          detail_text(local_time(r.at),left+140,y+12,200,muted);
          if(r.rating>=0) label(std::to_wstring(r.rating),right-150,y+12,70,ink,18);
          if(r.change!=INT_MIN){
            const W ch=(r.change>0?L"+":L"")+std::to_wstring(r.change);
            label(ch,right-74,y+12,60,r.change>0?win:r.change<0?loss:muted,18);
          }
        }
        y+=50;
      }
      if(data.results.empty()) line(L"No ranked results yet",L"Sign in to YouGame and play Ranked: your results show here.",L"",muted);
    } else if(category==10){
      // Brawl Online's leaderboard (owner 12-12: match it): a table of position, rank badge, player and code, main,
      // rating and record; your row tinted in the accent, and pinned under the table when you are not in it.
      auto rtext=[&](W t,int x,int yy,int a,COLORREF c,bool bold=false){
        RECT rc=rect(x,yy,a,19);auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,c);
        DrawTextW(dc,t.c_str(),-1,&rc,DT_RIGHT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);SelectObject(dc,old);(void)bold;
      };
      auto blend=[](COLORREF a,COLORREF b,double k){return RGB((int)(GetRValue(a)*(1-k)+GetRValue(b)*k),(int)(GetGValue(a)*(1-k)+GetGValue(b)*k),(int)(GetBValue(a)*(1-k)+GetBValue(b)*k));};
      const int cPos=left+4, cBadge=left+50, cPlayer=left+88, cRec=right-70, cRate=right-150, cMain=right-210;
      auto main_of=[&](const W& user){for(auto& pl:data.players) if(!user.empty()&&!_wcsicmp(user.c_str(),pl.code.c_str()))return pl.main;return -1;};
      const W me_user=data.me_known?data.me.code:W();
      auto row=[&](const yg::Standing& r,bool me){
        const int h=44;
        if(me) box(left,y,span,h,blend(p.page,p.accent,0.18),6);
        else box(left,y+h-1,span,1,p.line);
        rtext(r.place>0?std::to_wstring(r.place):W(),cPos,y+12,34,me?ink:p.text2);
        yg::draw_badge(dc,r.rating,S(cBadge),S(y+9),S(26));
        const int nameW=std::max(60,cMain-cPlayer-110);
        label(r.name,cPlayer,y+15,nameW,ink,20);   // the Melee font is short: centred on the row with the code
        const int nw=std::min(nameW,MulDiv(skin::melee_width(dc,w,r.name,20),96,g_dpi));
        detail_text(r.user,cPlayer+nw+10,y+12,std::max(0,cMain-cPlayer-nw-16),muted);
        const int mm=main_of(r.user);
        if(mm>=0) yg::draw_stock(dc,mm,S(cMain+8),S(y+10),S(24));
        rtext(r.rating>=0?std::to_wstring(r.rating):W(),cRate,y+12,70,ink);
        rtext(r.matches>=r.wins&&r.wins>=0?std::to_wstring(r.wins)+L" - "+std::to_wstring(r.matches-r.wins):W(),cRec,y+12,66,p.text2);
        y+=h;
      };
      detail_text(L"Melee Unlocked  \u00B7  Ranked singles  \u00B7  Top 10",left,y,span-190,muted); y+=28;
      detail_text(L"#",cPos+20,y,20,muted); detail_text(L"Player",cPlayer,y,120,muted); detail_text(L"Main",cMain,y,50,muted);
      rtext(L"Rating",cRate,y,70,muted); rtext(L"W - L",cRec,y,66,muted); y+=24;
      box(left,y,span,1,p.line); y+=2;
      bool any=false, me_listed=false;
      for(auto& r:data.leaders) if(matches(r.name+L" "+r.user)&&(!friends_only||isfriend(r.user))) {
        any=true; const bool me=!me_user.empty()&&!_wcsicmp(me_user.c_str(),r.user.c_str()); me_listed|=me;
        row(r,me);
      }
      if(!any)line(data.leaders.empty()?L"Leaderboard unavailable":L"No matches in the top 10",L"Results come from the public YouGame ladder.",L"",muted);
      if(any&&!me_listed&&data.me_known&&data.me.rating>=0&&!*q){   // you, under the table
        y+=10; box(left,y,span,1,p.line); y+=8;
        yg::Standing mine{data.me.name,data.me.code,0,data.me.rating,-1,-1};
        row(mine,true);
      }
    } else {
      detail_text(L"Choose a YouGame friend to open a room and invite them.",left,y,span,muted); y+=34;
      bool any=false;
      for(auto pl:data.players) if(!pl.you && (pl.friend_||pl.link==1) && !pl.code.empty() && matches(pl.name+L" "+pl.code)){
        any=true;
        line(pl.name,pl.code,L"",ink,pl.rating);
        if(y-57>=top && y-4<=bottom)button(L"Invite to room",right-151,y-46,140,[pl]{
          if(g_playing||running_game_window()){message=L"Use Invite on an empty room door in the running game.";return;}
          if(yg::repeat_press())return;
          if(yg::invite_with_rules(narrow(pl.code),values["@mode"],values["@stocks"],values["@items"]?values["@items"]-1:255,values["@privacy"],values["@size"]))close();
          else message=L"No connect code available. Invite them from the room or use a party invite.";
        },true);
      }
      if(!data.offline_friends.empty()){   // offline friends under the online ones (owner 12-12)
        bool header=false;
        for(auto pl:data.offline_friends) if(matches(pl.name+L" "+pl.code)){
          if(!header){detail_text(L"Offline",left,y+6,span,muted);y+=34;header=true;}
          any=true;
          line(pl.name,pl.code,L"Offline",muted,pl.rating);
        }
      }
      if(!any)line(L"No friends found",L"Sign in and search by YouGame name or code.",L"",muted);
    }
  } else {
    if(category==6&&!find) {
      auto preset=[](int seats,int team,int items){if(!put({{"@size",seats},{"@mode",team},{"@stocks",4},{"@items",items}})) message=L"Could not save rules.";};
      button(L"Singles",left,y,100,[=]{preset(2,0,0);});
      button(L"Doubles",left+108,y,108,[=]{preset(4,1,0);});
      button(L"Party",left+224,y,88,[=]{preset(6,0,3);});
      y+=50;
    }
    const int columns=right-left>=680?2:1, gap=18, span=(right-left-gap*(columns-1))/columns;
    int ys[]={y,y},block=0;
    std::map<std::string,bool> seen;
    for(int i=0;i<(int)std::size(rows);) {
      const auto& first=rows[i]; std::vector<Row> group;
      while(i<(int)std::size(rows)&&rows[i].group==first.group&&!wcscmp(rows[i].section,first.section)){
        auto r=rows[i++];
        if(r.group!=6 && find ? settings_search::matches(narrow(q),narrow(W(r.label)+L" "+r.section+L" "+tabs[r.group])+ " "+r.key)&&!seen[r.key] : category==r.group){
          group.push_back(r);seen[r.key]=true;
        }
      }
      if(group.empty())continue;
      int col=columns==2 && ys[1]<ys[0]?1:0;
      int x=left+col*(span+gap);int& yy=ys[col];++block;
      box(x,yy+3,3,17,p.accent);label(first.section,x+12,yy+4,span-18,ink,18);yy+=31;
      box(x,yy,span,48*(int)group.size()+2,surface,9,p.line);yy++;
      for(auto r:group){
        int v=values[r.key]; bool toggle=r.max==1&&!r.choices;
        int end=x+span-14;
        if(yy>=top && yy+48<=bottom){
          if(hot==(int)hits.size())box(x+3,yy+2,span-6,44,p.raised,6);
          auto apply=[r,v](int direction) {
            if(std::string(r.key)=="lcancel_flash_mode" && v>=2 && v<=4){advanced("game");return;}
            int next=v+direction*r.step;
            if(r.choices||r.max==1)next=next<r.min?r.max:next>r.max?r.min:next;
            if(std::string(r.key)=="lcancel_flash_mode" && next>=2 && next<=4) next=direction>0?5:1;
            message.clear();
            if(!put({{r.key,std::clamp(next,r.min,r.max)}})&&message.empty())message=L"Could not save settings.";
          };
          if(toggle) hits.push_back({rect(x,yy,span,48),[apply]{apply(1);}});
          else {
            hits.push_back({rect(end-135,yy,35,48),[apply]{apply(-1);}});
            hits.push_back({rect(end-100,yy,112,48),[apply]{apply(1);}});
            if(!r.choices) {
              if(dragging==(int)tracks.size())v=drag_value;
              tracks.push_back({rect(end-112,yy+26,end-10-(end-126)-28,17),r});
            }
          }
        }
        label(r.label,x+15,yy+16,span-(toggle?82:171),ink,16);
        if(toggle){
          // Owner 12-14 ("the alignment on these looks terrible"): a smooth pill, the knob inside it, centred on the row.
          Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
          auto col=[](COLORREF c){return Gdiplus::Color(255,GetRValue(c),GetGValue(c),GetBValue(c));};
          const float tw=(float)S(38), th=(float)S(22), tx0=(float)S(end-38), ty0=(float)S(yy+13);
          Gdiplus::GraphicsPath pill; pill.AddArc(tx0,ty0,th,th,90,180); pill.AddArc(tx0+tw-th,ty0,th,th,270,180); pill.CloseFigure();
          Gdiplus::SolidBrush track(col(v?p.accent:p.line)); g.FillPath(&track,&pill);
          const float pad=(float)S(3), kd=th-2*pad;
          Gdiplus::SolidBrush knob(col(v?RGB(255,255,255):muted)); g.FillEllipse(&knob,v?tx0+tw-pad-kd:tx0+pad,ty0+pad,kd,kd);
        }else{
          W value=std::to_wstring(v);
          if(r.choices){std::wistringstream options(r.choices);for(int j=0;j<=v;j++)std::getline(options,value,L'|');}
          // Owner 12-14 ("alignment and centering needs to be better"): the arrows on the value's line, the value
          // centred between them, the bar centred under it.
          const int ax0=end-126, ax1=end-10, mid_w=ax1-ax0-20, vy=r.choices?yy+15:yy+9;
          label(L"<",ax0,vy,12,p.accent);label(L">",ax1-8,vy,12,p.accent);
          { RECT rc=rect(ax0+14,vy-1,mid_w-8,19);auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ink);
            DrawTextW(dc,value.c_str(),-1,&rc,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old); }
          if(!r.choices){
            const int bx=ax0+14, bw=mid_w-8, fill=bw*(v-r.min)/std::max(1,r.max-r.min);
            box(bx,yy+33,bw,3,p.line,1);box(bx,yy+33,std::max(1,fill),3,p.accent,1);box(bx+fill-5,yy+29,11,11,p.accent,5);
          }
        }
        yy+=48;box(x+10,yy-1,span-20,1,p.line);
      }
      yy+=23;
    }
    y=std::max(ys[0],ys[1]);
    if(!block){label(L"No settings found",left,y,right-left,muted);y+=48;}
    if(category==6&&!find){
      if(y>=top&&y+32<=bottom)button(L"Choose friend",left+171,y,150,[]{choose(7);});
      if(y>=top&&y+32<=bottom)button(L"Create room",left,y,159,[]{
        if(yg::repeat_press())return;
        yg::set_room_rules_want(values["@mode"],values["@stocks"],values["@items"]?values["@items"]-1:255);
        yg::set_room_settings_want(values["@privacy"],values["@size"],"");
        close();yg::create_room(values["@privacy"]==0);
      },true);
      y+=50;
    }
  }
  RestoreDC(dc,save);
  limit=std::max(0,y+scroll-bottom+10);
  if(scroll>limit){scroll=limit;repaint();}
  if(limit){int track=bottom-top,thumb=std::max(20,track*track/(limit+track));box(right+10,top+(track-thumb)*scroll/limit,4,thumb,p.line,2);}
  detail_text(message.empty()?L"Esc   Back     /     Ctrl + F   Search":message,left,height-31,right-left,muted);
}


BOOL CALLBACK locate(HWND w,LPARAM id){
  DWORD owner=0; GetWindowThreadProcessId(w,&owner);
  if(owner!=(DWORD)id || IsWindowVisible(w))return TRUE;
  wchar_t cls[64]={}; GetClassNameW(w,cls,64);
  if(wcscmp(cls,L"MeleePortWindow"))return TRUE;
  panel=w; return FALSE;
}
void advanced(const std::string& tab){
  if(waiting||panel)return;
  if(g_playing || running_game_window()){message=L"Use F1 while the game is open.";return;}
  if(!file_exists(game_exe())){message=L"Install the game to use all settings.";return;}
  if(game_exe_version_mismatch(game_exe()))return;
  if(!tab.empty())settings_standby_stop();
  standby_tab=tab;
  settings_standby_start();
  standby_tab.clear();
  if(!g_settings_standby){message=L"Could not load game controls.";return;}
  waiting=true; deadline=GetTickCount64()+15000;
  ShowWindow(search,SW_HIDE);SetTimer(page,33,80,nullptr);repaint();
}
void tick(){
  if(!waiting && !panel) return;
  if(!g_settings_standby || WaitForSingleObject(g_settings_standby,0)!=WAIT_TIMEOUT || (waiting && deadline<GetTickCount64())){
    if(waiting)message=L"Game controls could not load.";
    waiting=false;panel=nullptr;join_panel_input(nullptr);KillTimer(page,33);settings_standby_stop();
    load(); ShowWindow(search,SW_SHOWNA);repaint();return;
  }
  if(!waiting)return;
  EnumWindows(locate,(LPARAM)GetProcessId(g_settings_standby));
  if(!panel)return;
  SetWindowLongPtrW(panel,GWL_STYLE,WS_CHILD|WS_CLIPSIBLINGS|WS_CLIPCHILDREN);
  SetLastError(0);
  if(!SetParent(panel,page)&&GetLastError()!=0){panel=nullptr;deadline=0;return;}
  resize();waiting=false;
  join_panel_input(panel);
  SetEvent(g_settings_show);repaint();
}
LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){
  switch(m){
    case WM_ERASEBKGND:return 1;
    case WM_PRINT:case WM_PRINTCLIENT:draw(w,(HDC)a);if(!panel)print_client_children(w,(HDC)a);return 0;
    case WM_PAINT:{
      PAINTSTRUCT ps{};HDC dc=BeginPaint(w,&ps);RECT c{};GetClientRect(w,&c);
      HDC buf=CreateCompatibleDC(dc);HBITMAP bmp=CreateCompatibleBitmap(dc,c.right,c.bottom);
      auto old=SelectObject(buf,bmp);draw(w,buf);BitBlt(dc,0,0,c.right,c.bottom,buf,0,0,SRCCOPY);
      SelectObject(buf,old);DeleteObject(bmp);DeleteDC(buf);EndPaint(w,&ps);return 0;
    }
    case WM_CTLCOLOREDIT:{
      auto p=skin::look();if(!skin::shown())p.page=C_CONTENT_TOP;SetTextColor((HDC)a,RGB(240,240,246));SetBkColor((HDC)a,p.page);
      SetDCBrushColor((HDC)a,p.page);return (LRESULT)GetStockObject(DC_BRUSH);
    }
    case WM_COMMAND:if(HIWORD(a)==EN_CHANGE){scroll=0;hot=-1;repaint();}return 0;
    case WM_TIMER:if(a==33)tick();else if(!panel&&!waiting&&(category==7||category==8||category==10)){yg::game_wants_view();repaint();}return 0;
    case WM_MOUSEWHEEL:if(dragging>=0)return 0;scroll=std::clamp(scroll-GET_WHEEL_DELTA_WPARAM(a)/120*48,0,limit);repaint();return 0;
    case WM_MOUSELEAVE:hot=-1;repaint();return 0;
    case WM_SETCURSOR:   // the launcher's own pointer here too, open over what can be clicked (owner 12-12: it went back to Windows')
      if(LOWORD(b)==HTCLIENT){
        if(launcher::pad::hand_shown()){SetCursor(nullptr);return TRUE;}
        if(HCURSOR h=launcher::melee_look::hand_now(hot>=0,HIWORD(b))){SetCursor(h);return TRUE;}
      }
      break;
    case WM_CAPTURECHANGED:dragging=-1;repaint();return 0;
    case WM_LBUTTONDOWN:{
      pressed_here=true;
      POINT pt{(short)LOWORD(b),(short)HIWORD(b)};
      for(int i=0;i<(int)tracks.size();i++)if(PtInRect(&tracks[i].rect,pt)){
        dragging=i;track_value(tracks[i],pt.x);SetCapture(w);repaint();break;
      }
      return 0;
    }
    case WM_MOUSEMOVE:case WM_LBUTTONUP:{
      if(dragging>=0 && dragging<(int)tracks.size()){
        auto track=tracks[dragging];track_value(track,(short)LOWORD(b));
        if(m==WM_LBUTTONUP){
          dragging=-1;ReleaseCapture();
          if(!put({{track.row.key,drag_value}}))message=L"Could not save settings.";
        }
        repaint();return 0;
      }
      POINT pt{(short)LOWORD(b),(short)HIWORD(b)};
      int n=-1;for(int i=0;i<(int)hits.size();i++)if(PtInRect(&hits[i].rect,pt))n=i;
      if(n!=hot){hot=n;repaint();}
      if(n>=0){HCURSOR h=launcher::melee_look::hand_now(true,m);SetCursor(h?h:LoadCursorW(nullptr,IDC_HAND));}
      TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};TrackMouseEvent(&track);
      if(m==WM_LBUTTONUP && n>=0 && std::exchange(pressed_here,false)){auto run=hits[n].action;run();repaint();}
      if(m==WM_LBUTTONUP)pressed_here=false;
      return 0;
    }
    case WM_DESTROY:join_panel_input(nullptr);dragging=-1;page=nullptr;panel=nullptr;waiting=false;hits.clear();DeleteObject(font);font=nullptr;search=nullptr;return 0;
  }
  return DefWindowProcW(w,m,a,b);
}
void open(int n){
  if(!page){
    WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"MU.Native.Settings";wc.lpfnWndProc=proc;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    RegisterClassW(&wc);
    page=CreateWindowExW(0,wc.lpszClassName,L"",WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,0,0,0,0,g_main,nullptr,wc.hInstance,nullptr);
    if(!page)return;
    RECT c{};GetClientRect(g_main,&c);
    search=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,S(22),S(21),S(c.right<S(920)?114:150),S(19),page,nullptr,wc.hInstance,nullptr);
    font=CreateFontW(-S(14),0,0,0,FW_MEDIUM,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    SendMessageW(search,WM_SETFONT,(WPARAM)font,FALSE);SendMessageW(search,EM_LIMITTEXT,120,0);
    SetTimer(page,34,1800,nullptr);
    resize();ShowWindow(page,SW_SHOWNA);
  }
  load();choose(std::clamp(n,0,11));
  if(!g_launcher_test)SetFocus(search);
}
} // namespace hub
