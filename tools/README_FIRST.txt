Angry Birds Seasons for Nintendo Switch (abseasons_nx)
======================================================

Runs the Android game Angry Birds Seasons (the "AB Seasons WP" edition,
built on Rovio's Seasons 6.6.2) on a Switch with Atmosphere. It contains
no game data: you supply the APK.

1. Copy switch/abseasons_nx/ to the SD card.
2. Put the APK of Angry Birds Seasons (com.rovio.angrybirdsseasons.wp,
   armeabi-v7a) in sd:/switch/abseasons_nx/, under any file name: it is
   renamed game.apk.
3. In sphaira: Homebrew > Angry Birds Seasons > Install Forwarder.
4. Launch the new Angry Birds Seasons icon on the HOME menu. The first
   start installs the game program for that icon, restarts, and unpacks
   the game's library from the APK (once).

Controls:
- In a level: the left stick aims, A launches, A again uses the bird's
  power (the Teleport bird: move the hand with the left stick, then A).
  B lets go of the bird. The right stick moves the view (left/right) and
  zooms (up/down); ZL/ZR zoom too. Y goes back to the slingshot's view,
  L / D-pad left-right: slingshot or target view. - opens the power-ups
  and the Mighty Eagle (move between them, A uses one, - or B closes).
  Hold X: restart. + pauses, R switches to the pointer (a hand).
- In the menus: the stick or D-pad moves between buttons, A presses, B goes
  back, L/R change season on the episode page and turn pages elsewhere, and
  the right stick brings out the pointer.
- The touch screen works as on a phone.
- The shop is free: real-money items cost nothing and bird-coin items are
  not charged. Power-ups read FREE, and the game's offers to buy them do
  not show. config.ini [game] all_bird_wear = true puts every hat in the
  Bird Wear journal.
- Online: the game uses the edition's servers when the console is online
  and logs in by itself as a guest named after your Switch profile (your
  name on the leaderboards). config.ini [network] online = false turns it
  off.
The full list is in README.md.

Settings: sd:/switch/abseasons_nx/config.ini (written at the first start).
Saves:    sd:/switch/abseasons_nx/data/files/
Problems: sd:/switch/abseasons_nx/debug.log and crash.log
