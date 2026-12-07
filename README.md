# abseasons_nx

**Angry Birds Seasons for Nintendo Switch** -- a wrapper that runs the Android game's own
32-bit (armeabi-v7a) build on the Switch, on the [android32](https://github.com/aks796/android32)
runtime, libnx32 and mesa32. It ships no game code or data: the player brings the APK.

The game is the "AB Seasons WP" fan edition (`com.rovio.angrybirdsseasons.wp`), built on Rovio's
Angry Birds Seasons 6.6.2 (Rovio's Fusion engine). Rovio's own Angry Birds Seasons 6.6.2
(`com.rovio.angrybirdsseasons`) has the same game code and should run too (not tested yet),
without WP's extra episodes and its online services.

## Install

1. Copy `switch/abseasons_nx/` from `SD_CARD.zip` to the SD card.
2. Put the APK in `sd:/switch/abseasons_nx/` under any name (it becomes `game.apk`).
3. In sphaira: Homebrew > Angry Birds Seasons > Install Forwarder, then start the new icon.

## Controls

| | In a level | In the menus |
| --- | --- | --- |
| Left stick | pull the bird back and aim | move between buttons |
| D-pad | fine aim while pulling; else slingshot / target view | move between buttons |
| A | launch; again: the bird's power | press |
| B | let go of the bird | back / close |
| Right stick | move the view, zoom | the pointer |
| ZL / ZR | zoom out / in | |
| L / R | L: slingshot / target view; R: the pointer | L / R: season (episode page), page or tab |
| Y | back to the slingshot's view at the game's zoom | |
| X (hold) | restart | |
| - | power-ups and the Mighty Eagle | |
| + | pause | resume (pause page) |

The touch screen works as on a phone. `config.ini` (written at the first start) has the options.

## Online

With the console online, the game reaches the edition's own servers (the cloud configuration,
the time, the leaderboards). It logs in by itself as a guest named after your Switch profile
(its nickname, up to 12 characters): that is your name on the leaderboards and the Pig
Challenge. The menu's Log In button (the edition's Spirit Account, whose service is down) and
the side panel of web links are gone. `[network] online = false` in config.ini keeps the game
offline.

Rovio's services are gone: the shop is free (`[game] free_shop`) -- power-ups read FREE and cost
no coins -- and the game's offers and reminders to buy them are not shown. `[game] all_bird_wear`
puts every hat in the Bird Wear journal (the save keeps only what was earned). The date
comes from the console when the time server cannot be reached (the advent calendars open by
date), and ads are off.

## Building

`./build.sh` (Docker, the vita2hos toolchain image), `launcher/build.sh`, or
`tools/package_sd.sh` for both and `SD_CARD.zip`. See [NOTES.md](NOTES.md).

## License

MIT, see [LICENSE](LICENSE). Angry Birds is Rovio Entertainment's.
