# Level Plus

Adds a round pen button (bottom-right, above the book) to the Saved Levels screen. In edit mode each level gets a ≡ handle;
drag it to move the level. Touching anywhere else scrolls as normal.

## Building (no PC toolchain needed)
1. Make a new GitHub repo and upload everything in this folder (including `.github`).
2. Go to the repo's **Actions** tab → the "Build Geode Mod" run starts on push.
3. When it finishes, download the **Build Output** artifact → it contains `lusca.saved-level-reorder.geode`.
4. Put that file in your Geode mods folder (or install it from the Geode menu) and restart GD.

If a build fails, the error is in the Actions log for that platform.

## Limits (v1)
- Moves only within the current page. To move a level to another page, drag it to the top/bottom
  of the page, flip page, repeat.
- Order is saved separately for each folder (and for "all levels").
- Newly saved levels appear at the top.

## AREDL placements (v1.2.0)
Level cells show the level's position on the AREDL ("#409 AREDL") or, for platformers,
the AREDL platformer list ("#3 AREPL"). Data comes from api.aredl.net and is downloaded once per session.
Turn it off in the mod's settings. Uninstall Integrated Demonlist to avoid two labels.

Label style based on Integrated Demonlist by hiimjasmine00 (MIT).

## Level thumbnails (v1.4.0)
Level cells show the level's screenshot from the Level Thumbnails server
(levelthumbs.prevter.me, by cdc and prevter). Needs ImagePlus to decode WebP.
Turn it off in the mod's settings. Disable the Level Thumbnails mod if you have it, to avoid doubling up.

## Compact lists (v1.6.0)
Level, map pack and list rows are smaller, so more fit on screen. The AA button in the bottom-left
of a level list switches between small and big rows (bright = small). It's also in the mod's settings.
Disable the Compact Lists mod if you have it: while it's on, Level Plus leaves this feature off.

Based on the idea of Compact Lists by Cvolton (separate implementation).

## Steam avatar (v1.7.0)
The profile button on the main menu shows your current Steam profile picture (Windows only, Steam has to be
running). Your Steam ID is read from this PC and used to look up your public profile on steamcommunity.com.
Turn it off in the mod's settings.

## Thumbnail fixes (v1.7.1)
If the thumbnail server has a problem, levels are now tried again instead of staying blank until GD restarts, and
the level page falls back to the small image. The reason for a failed download is written to the Geode log.
