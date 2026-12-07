# abseasons_nx: porting notes

## Libraries

| Library | Version | Location |
| --- | --- | --- |
| android32 | "Base" (main; code 942563a), not edited | `runtime/` (symlink to `../../libraries/android32`) |
| libnx32 | 4.12.0 (release zip) | `../libnx32/prefix` |
| mesa32 | Mesa 20.1, "Prebuilt" | `portlibs32/` |

NPDM program id 0x0100000000001017; SD folder `/switch/abseasons_nx`.

## The game

The APK analysis is `../NOTES.md`; the research behind the controller script (with listing
references) is in `../research/` (level, menus, shop/offline).

## Where it started

From Angry Birds Forever's port (`abforever_nx`, Classic 7.3.0 on the same engine): the files are
renamed `abse_*` (abf_* there), with Seasons' library name, Lua addresses, AES key and NPDM id.
The C side (boot, Java, audio, EGL, loader, input, cursor, focus ring, outlines) is Forever's,
which was tuned on hardware; `abse_ctl.lua` is rewritten for Seasons.

## What Seasons needed beyond Forever

### The device score at nativeInit (the C++ streams)

gamelogic.lua's first lines call `NativePlatformScore.getPerformanceScore / getMemoryScore`. The
engine reads /proc/meminfo and /proc/cpuinfo with `std::ifstream`; its gnustl opens a file with
`fopen` and then reads with `read()` on the FILE's descriptor (bionic's `fileno`, inlined: the
short at offset 14). The runtime answers /proc with a `funopen` FILE over one of its in-memory
descriptors, `_file` -1: the first read failed, gnustl threw `ios_base::failure` ("basic_filebuf::
underflow error reading the file") and nothing caught it -- abort() at nativeInit.
`abse_stdio.c` lays its own `fopen` over the game's import (`port_imports`): such a FILE is given
its descriptor (the cookie funopen was handed, first in newlib's own record) as `_file`. It also
answers the CPU's top clock (`cpuinfo_max_freq`, absent on Horizon) with 1785 MHz from a real file
(`data/cpu_max_freq`): the score is then performance 2, memory 2 (all particle effects on).
A runtime fix would help every port (the runtime's /proc FILEs could carry their descriptor);
not made here (the runtime is not edited from a port).

### Emulator only: VQDMULH by scalar

Ryujinx 1.1.1098's A32 decoder has no VQDMULH / VQRDMULH by scalar (158 sites, the image
decoders: the first splash reaches one). `abse_loader.c` points each at a stub (8 words, in the
last quarter of the emulator pool) that calls `abse_emu_neon_call` (`abse_emu.S`: the NEON
registers, flags and FPSCR saved) and `abse_emu_neon()` (C) works it out. Never on a Switch.

### The controller script (`abse_ctl.lua`)

Menus: Forever's machinery (every button, roles, keys, reveal, centring, the ring's sprite), for
Seasons' framework: ui.Image.hitTest boxes (frame w/h/px/py, hanchor/vanchor, privateScale, the
press shrink undone), unscaled scroll offsets, the free-scrolling episode carousel (velX,
target nil at rest), popups as non-timed children of notificationsFrame and as frames pushed onto
the page (the topmost child of the root that only holds buttons and has no size), slider frames
never items, the main menu by `root.name == 'mainMenu'`, tabs (seasons on the episode page, the
shop's pages) as L/R targets, the level end's menu button as B. A popup with no buttons: A taps
it (flag 256).

Levels: Space's model. The bird `objects.world[currentBirdName]`, the rest point
`levelStartPosition`, the full pull `shootMaxLength` (5.4); the touches are the same as
Forever's (grab on the bird, drag, release past 2). Special 2 = the Teleport bird
(`onTouchStart == 'startTeleportSpecialty'`). Camera: the stick moves `cameraAnimationSlider`
as a finger's drag does and sets `currentZoomedScale` (maxZoomLevel off), with sweepSpeed 0, no
camera target and no automatic return while steered; the view is put at once where
doItAllCamera would ease it (getTempBirdCamera / getTempCastleCamera). The game returns the
camera after a shot itself; 8 s on with the next bird waiting and the camera not steered, the
script does. Y: the game's own slingshot view at the game's zoom, always. Zoom (the stick, ZL /
ZR): the view's bottom stays on the line the game's own views have (view_limits: the bird and
castle cameras' py + H/2/sx, by the slider), and the furthest zoom out keeps the view's top
inside objects.topLimit (past it the game's repositionScreen pushes the view down: at
minWorldScale the view spans topLimit..bottomLimit, a band of ground under the game's line).

The level's own menu ('-', flag 128): the power-up slider opens and the HUD's buttons become
focus stops (power-ups first, the Mighty Eagle, the power birds); it closes with '-' or B, and
by itself when a power-up starts, the eagle's bait or a power bird is put on the slingshot.

Offline parts: with `[game] free_shop`, `CloudPayment` is ready and FREE (purchases answered by
`NativeCloudPayment.onProductPurchased` next update; coin packs carry their coins), coin
purchases are charged 0, ads removed once. Always: `native.TimeStamp` answers from the console's
clock when the time server does not (then `dateUpdated()`), so the calendars open as they did
online. The main menu's Toons TV button is hidden (it only opens a website); the Log In button
stays (Spirit Account, the edition's; Guest works, see Online).

Lua 5.1 allows 200 locals per function: the script's sections are `do ... end` blocks.

## Online

`abse_net.c` gives the game's library real sockets (pvztouch's `pvz_net.c`), as its own import
table (`port_module_imports`: socket ... shutdown on the console's BSD sockets), while the rest
of the runtime stays offline. `[network] online = false` in config.ini turns it off.

- libcurl 7.46 resolves with c-ares (UDP to the DNS servers itself, no getaddrinfo import); its
  servers come from `__system_property_get("net.dnsN")`: the console's (nifm), then 1.1.1.1 and
  8.8.8.8. curl re-sets SIGPIPE around every transfer step: `sigaction(SIGPIPE)` is kept here,
  quietly (the runtime logs every sigaction).
- The log names each server the game connects to (`[net] the game connects to ...`, 16 at most).
- The edition's servers: `http://nq.ddns.net:7873` (147.45.197.213: cloud manifest, time, graph)
  and a PlayFab clone at `http://147.45.197.213:7895/hClient/` (LoginWithCustomID, TitleId
  "47.4"). Both answered on 2026-10-06.
- Guest log-in (the popup's Guest button, `loginWithCustomId`): the script raises
  ABSE_FLAG_ASK_NAME, the Switch keyboard asks for a name (any, 12 characters, kept in
  `data/player_name`), then the log-in runs (ABSE_CMD_NAME_DONE). `abse_guest.c` hooks
  `PlayFabWrapper::setUserName` (lib+0xf6dd8, ARM; the original continues in abse_hooks.S) and
  replaces the engine's "Guest" + 6 characters name with the typed one (a std::string made by
  the library's own constructor, lib+0x651674 Thumb). Nothing typed: the game's Guest name.
  The display name sent is `name$<device id>`; leaderboards show what is before the '$'.
- Device id (`DeviceIDCreator.getUniqueId`): the runtime's `rt_device_id()` (android32 00303c9,
  Labyrinth 2's scheme): SHA-256 of "abseasons_nx:" + the console's serial number (first 8 bytes,
  hex), else of "abseasons_nx:user:" + the console user's id, else random; kept in `data/device_id`.
- The Spirit Account log-in is a web OAuth dialog (`https://m.spiritaccount.net/v2.7/dialog/oauth`,
  redirect `fbconnect://success`): it needs the web applet with a callback URL, and the service
  is down (its accounts were lost); the button stays.
- Ryujinx cannot show any of it: a non-blocking connect returns EAGAIN there and UDP to itself
  fails (the self-test line), so DNS never answers. Hardware only.

## Hardware round 1 (2026-10-06)

- Quest menu: B closes the menu (a quest's X is a button of its own, back score NOT_BACK); the
  crash on closing it was the rubber band drawn while the ingame load group was unloaded
  (`band_guard`: drawRubberband skipped then, logged once with a traceback).
- Tutorial slingshot half missing: INGAME_BIRDS.compo.json's homing-hat and powerup slingshot
  objects drew over the basic one; `abse_fixups.c` drops them when the file is opened and puts it
  back in its container (literal-only LZMA, `abse_lzenc.c`, then AES: the compo loader requires
  the container).
- The Angry Birds 2 cards on the episode page (`g_extra_pages`) are emptied (`extras_off`).
- Episode carousel: a spring (K 15) to the target card; holding left/right steps with it and
  stops at the first and last pack.
- Y: follow the bird in flight, else back to the slingshot (0.45 s smoothstep, the game's zoom)
  (round 2: always the slingshot, see Levels).
- Rings around each button from its sprite (as abforever), PVR v3 and WebP sheets included.
- Level end: focus on the skip button the moment it shows, then on Next.

## Hardware round 2 (2026-10-06)

- Menus under 60 fps: the controller script walked the whole UI tree every update -- on the
  episode page about 700 frames (31 packs of ~18 parts each): 12-15 ms an update in Ryujinx on
  an M1 (abforever's packs are fewer and simpler). Now: each frame's own facts and box kept
  half a second (SC.fact), subtrees with nothing to press skipped (SC.quiet; a hidden frame
  holding buttons keeps its parent walked), names read once an update (the ENV cache), item
  lines formatted only when changed, and the whole scan only when the screen may have changed
  (LS: a quick signature of the page, its shown frames, the popups, the combined menu's frame,
  the pause page; a button pressed (input flag 32) or a finger, then 20-30 updates; twice a
  second anyway) -- between scans the items move with their scrolling frame and the focused
  one is measured again. Episode page ~2 ms an update in Ryujinx; the bridge logs
  `[lua] script: ...` every 10 s when the script costs over 3 ms or frames come late.
  (Profiling: os.clock calls are slow in Ryujinx; per-call wrappers distorted the numbers.)
- Episode strip ends: its cards carry +2 in the item's shape field (strip); a push with any
  left / right from one stays on the strip's cards and stops at the first / last pack.
- Popups anywhere are modal (SC.modal: MessageBox, the prompts, the tournament's and
  calendar's popups, ... by class, in ui or the game's globals): the Bird Wear tutorial is a
  MessageBox inside the journal popup.
- The journal's tab showing is a hidden CHANGE_TAB button (its picture drawn in its place): it
  stays a focus stop, so a pressed tab keeps the focus.
- Zoom / Y: see Levels (round 1's floor was bottomLimit: after Y the view sat 236 units below
  the game's own in the tutorial).
- Online: the socket pool ran dry after minutes on hardware (socket(): ENOBUFS): 8 x (128 + 256
  KB) now, 48 KB a socket to start; the log lists the open sockets by server at 16/32/48 and
  when the pool is full.

## Hardware round 3 (2026-10-06)

- Menus still under 60 on hardware (31-47 fps with the script at 3-4.7 ms an update on
  average; levels 55-59 fps at 0.45 ms): a full scan costs ~20 ms there, and round 2 scanned
  every update for 20-30 updates after each press or screen change. Now the scans after a
  change come at 0, 1, 2, 4, 8, 16 and 30 updates (LS.STEPS), once a second otherwise; with
  nothing moved the last item list goes back as it was; the math hooks return at once for the
  universe that already ran (the game calls them thousands of times an update). `[perf]` in
  debug.log (every 10 s while frames come late): our input, the game's update and draw (the
  script's share), our ring, and the swap (its wait for the display or the GPU) -- whether a
  slow menu is the game, the port or the GPU. The CPU runs at 1020 MHz after loading (boost
  mode throttles the GPU, so it is only for loading).
- Zoom: CAM.GROUND 0.45 -- zoomed out, the view's bottom goes down by up to 45% of the band of
  ground under the game's line (round 2: none).
- Power-ups free to buy (OX.free_powerups, with free_shop): price.coins 0 in g_iap_item_info for
  purchaseType powerup / powerup_upgrade / extrabirds (shown and charged as 0; the counts stay
  the game's -- the player did not want unlimited counts).
- Offers off (OX.no_nags, with free_shop): PausePage.showPage's customAdFrame (the "Don't give
  up!" PowerbirdReminderPopup, modal since round 2: it took the focus from the pause page) is
  emptied; PowerupReminder / SlingScopeOfferPopup.shouldShowPopup false; the coin shop's
  SlingScopeOfferPopup:new an empty hidden frame; Apprater.check false; powerupReminderShown kept
  false (gamelogic shows the failed level's reminder only while it is nil). Classes loaded with
  loadLuaFileToObject(..., ui) are in ui, not the globals.

## Hardware round 4 (2026-10-06)

- Menus at 33 fps: `[perf]` on hardware says the frame thread is on the CPU 25-26 ms a menu
  frame, the controller script 2-3 ms of it -- some 23 ms are the game's own (levels: 8-10 ms
  in all). Not boosting the CPU (the player's call). To say what the 23 ms are: abse_prof.c
  samples the frame thread (3 s every 45 s, every 2 ms: pause, read pc, resume) and logs the
  busiest 256-byte buckets, menus and levels apart ([prof]; [debug] profile). The script's
  share is cut again: the item list is a second return value, the same string while nothing
  moves, and the bridge then keeps its last items (no parse); whole scans are counted with
  their reasons ([lua] scans: ...) when over 30 in 10 s.
- Login: no buttons. OX.auto_login: a player never logged in (getLoginStatus 'loggedOut',
  lastLoginStatus not guest/facebook) gets loginWithCustomId(true) -- the game's own silent
  guest log-in -- once, a few seconds into the main menu; a returning guest is logged in
  again by the game at start-up. The name: the Switch profile's nickname (abse_user.c, back),
  through the setUserName hook; the keyboard (round 1's player_name) is gone.
- Main menu: Log In (facebookButton: the Spirit Account), the links slider (externalButton,
  externalSlider: YouTube, Twitter... pages) hidden with Toons TV (OX.DEAD).
- Camera: taking the view over from the game's camera (its overview, a shot's follow, zoomed
  out further than the stick goes) eased: place_view starts from the view on the screen
  (screen.x/y, worldScale) and the difference fades (CAM.TAKEOVER 7/s) -- round 3 jumped.
- Seasons' tabs (L/R, ZL/ZR) on the episode page: the focus goes to the strip's pack nearest
  the screen's middle once the strip has stopped there (S.retab); the strip's spring stops when
  the active tab changes (LS.tab_changed) -- round 3's focus stayed on the old pack and the
  spring pulled the strip back to it.

## Hardware round 5 (2026-10-06)

- `[prof]` on hardware (round 4's sampler): a menu frame is half the game's Lua -- 23% in
  luaH_getstr / luaH_get (lib+0x5811a4 / 0x581208: ltable.c's lookups by name), the rest of the
  interpreter around it (0x580000-0x592000) -- 14% waiting in system calls, our script ~10%;
  levels are 60% waiting (for the display). So the menus are the game's Lua UI (every frame
  walked by the interpreter at 1 GHz). The sampler now reads the game's Lua call stack too
  (abse_lua_game_state: L->ci, CallInfo.func, the closure's Proto) and names the busiest Lua
  functions by chunk and line range ("[prof] lua ..."), as the listings number them.
- Season tabs: the game scrolls to the first of allEpisodeKeys whose season it is (the
  season's last pack on the strip); the script finds the same key (LS.year_key) and gives that
  card prio 12 for 2 s, and the port focuses it at once (retab). The middle-pack fallback waits
  1.5 s (round 4 looked after 200 ms: the tab acts on release, the strip had not moved).
- Worlds: newest_level is now the first open regular level not completed
  (settingsWrapper.isLevelCompletedByName) -- the advent calendar opens all its doors by date;
  a world opened from its card on the strip starts there (screen_changed skips "used last"
  after a strip card's press; back from a level, it is that level).
- Rings: a level's button is a rounded box without its picture's outline (the calendar's
  square doors were circles).
- Shop: CombinedShopGroupItem.layoutPrice wrapped: a coin price of 0 reads FREE (coin hidden,
  text centred in fontButton, as the store's real-money prices).
- `[game] all_bird_wear`: BirdJournal / HatJournalFrame's own unlockAllStamps (a developer key
  toggles it) set on the classes; awardAllHats would complete the hat quests in the save.

## Hardware round 6 (2026-10-06)

- `[prof] lua` on hardware named the pack page's time: Frame.getChild (ui_components/Frame.lua
  217-230, 23% self) and Frame.update (279-290, 22% self), under EpisodeButton.update
  (menus/EpisodeButton.lua 601-680, 17% incl: ten getChild calls, isEpisodeUnlocked /
  isEpisodeStarLocked, the cloud icon) and ImageButton.update (192-290) -- all 31 cards updated
  every frame, drawn only on the screen (ScrollFrame.drawChildren culls). LS.mark_far marks the
  strip's cards more than 1.5 card widths beyond its clip (SC.far); OX.cull_cards wraps
  EpisodeButton.update to return at once for them.
- Season tabs (ZL/ZR) still lost the focus: the pick did not count as the player's move
  (S.moved 0 after only ZL/ZR), so once the season's pack lost its prio 12 the screen's
  "better first choice" (the pack last played, PICK) took the focus back; and the off-screen
  rule could move it after a second. The pick (and the fallback) now set S.moved.

## Hardware round 7 (2026-10-06)

- Season tabs (ZL/ZR), reproduced in Ryujinx with the [nav] log: the second press got the
  first one's pack (its prio 12 still standing), the off-screen rule then moved the focus, and
  the strip's spring (an explicit step, k dt up to 1.5 in a long frame) threw the strip end to
  end. Now the port hands the pressed tab's id to the script (8th argument of __abse.frame);
  LS.year_pick finds the season's pack as the game's tab does (the first of allEpisodeKeys
  whose season is the tab's meta) and names it in the report ("seq:id", a new seq each
  press); the port takes it at the top of menus() -- before the turning early-return -- once
  (older seqs marked done at the press), as the player's move (S.moved). The spring uses the
  critically damped solution over dt (no overshoot at any frame length). Ryujinx: 2016 -> 2015
  -> 2014 -> 2015 -> 2014 each on its pack (Ski Resort, On Finn Ice), the strip gliding there.

- Main menu's WP flag (the native RovioShelf: rovioshelf::RovioShelf::Impl, its catalog from
  the edition's CrossPromotion feed) and its red badge: the count is the shelf's products whose
  state is not 2 (installed and current; lib+0x1428cc), the state from Launcher.canOpenProgram
  (package, version) -- "no" for every one (9). abse_java.c answers it "yes" (no script calls
  it; the only native caller is the shelf): the badge goes, the flag stays.

## Hardware round 8 (2026-10-07)

- L/R and ZL/ZR on the episode page step from the season of the focused pack, not the game's
  active tab (the stick moves the focus along the strip, the tab stays; with the tab on 2016
  there was no "previous tab" and L turned a page). The port sends -1 / -2 (abse_lua_set_year_tab);
  LS.year_pick takes the focused pack's season (getAnyEpisode(card.episode).season, else the
  active tab's), the tab beside it (TAB_CLICKED items by x), and its pack, and answers
  "seq:pack:tab"; the port taps the tab (syn_tap) and focuses the pack. No middle-pack fallback
  (none at the first or last season). Ryujinx: from a 2011 pack L -> 2012, L -> 2013, ZR -> 2012.
- Level end: no ring while the level is ending and the HUD's skip button is not up yet
  (S.end_wait): the HUD's own buttons were all there was, and the ring went to the power-up
  button (bottom left) for that moment.
- Quests' "watch a video" (free_shop): questVideoReady kept true; RovioAds.show for
  'RewardVideo.QuestVideo' plays nothing, EID_QUEST_VIDEO_SUCCESS is notified the next update
  (OX.free_videos / OX.video_done) -- the quest logs give the hint as after a watched video.
- B with the quest log open over the pause page resumed the level under it: back_score gave
  every button 0 while the pause page was up (only Resume counted), so the log's close button
  had no back role and B fell to the port's PAUSE_PAGE resume. The rule now holds only for
  buttons under the pause page itself (pause_pp, by parents); a popup over it goes by its own
  (the log's back.button, 'CLOSE_QUEST_LOG' -> back 1). Ryujinx: pause, quest log, B -> the
  pause page again, mode stays paused.

## Status (2026-10-06)

Ryujinx: boots to the menus at build 202610060848+, menus, popups, a level (aim, camera) run.
Build 202610060915: first hardware test; 202610061045 (round 1) tested on hardware; round 2
awaits the next test.
