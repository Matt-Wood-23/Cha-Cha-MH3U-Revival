Cha-Cha JP {VERSION} for Windows x64
A native PC port of Monster Hunter 3 (tri-) G HD Ver. (Wii U, Japanese release), by static
recompilation. This build plays online on MH3U Revival servers, together with players of the
US and European game (see Online play below).

1. Extract the whole folder somewhere you can write to (not Program Files).
2. Put your dump of Monster Hunter 3 (tri-) G HD Ver. (Japanese) with update v96 in a folder
   named game next to Cha-Cha-JP.exe (or in the data folder below): a .wua archive, or the
   game and update folders (code, content, meta). The files are read where they are; nothing
   is copied.
3. Run Cha-Cha-JP.exe. Without the game's files it says what it needs and closes. On first
   start the game's shaders are compiled for your PC (a few seconds, once).

This is the portable version: because of portable.txt, settings, saves and caches are kept in
the data folder next to Cha-Cha-JP.exe. Delete portable.txt to use %APPDATA%\Cha-Cha instead
(shared with Cha-Cha for the US / European game: keep portable.txt if you play both). Saves
are under data\save.

Command line: Cha-Cha-JP --install <dump>  records a dump kept elsewhere;
              Cha-Cha-JP --game <dump>     plays a dump without recording it.

In game: Cha-Cha's settings are in the title's Game Options (Display, Graphics, Controller and
Keyboard Settings) and in the pause menu's CFG tab (also Camera Settings and Mods). The official
DLC, custom quests and mods are in your house's ダウンロードコンテンツ (Download Content) menu,
shown once you are online. F3 cycles the GamePad screen view, F11 switches fullscreen.

Loc Lac City (the city from Monster Hunter Tri in place of Port Tanzia): download
LocLacCity_<version>.zip from github.com/Matt-Wood-23/mh3u-loc-lac/releases (the same zip as the
Cemu pack), extract it into data\mods (where mods.ini is), restart Cha-Cha and tick Loc Lac City
in the ダウンロードコンテンツ menu's Mods before you go to Port Tanzia.

Controls: keyboard + mouse or any controller SDL supports (played as a Wii U Pro Controller).
Key bindings: input.ini in the data folder (see input.example.ini).

Online play: choose Network Mode in game. You join the MH3U Revival server named in
data\mh3u_server.txt, set to the official server; Cemu, Wii U and Cha-Cha players of the
Japanese, US and European games meet there (a Western player's quest shows in English). For a
friend's server, put its address in that file (host or host:port). On first use Cha-Cha
writes data\mh3u_account.txt, your player ID on Revival servers: keep it to stay the same
player. Chat: ZL starts chat mode, + opens the text box; type with the on-screen keyboard or
the PC keyboard (Ctrl+V pastes), Enter or + sends. R on the on-screen keyboard copies the
newest chat line to the clipboard (again: the line before), e.g. for a translator.
Event quests: the MH3U Revival launcher puts the official event quests in
data\mods\content\nativeCafe\quest; they show in the Tavern's Event Quests (Low / High / G).
More: https://github.com/Matt-Wood-23/mh3u-revival

Requirements: Windows 10/11 x64 and a Vulkan 1.2 graphics driver. SDL3 and the Microsoft
Visual C++ runtime DLLs are included.

This archive contains no game assets, disc image, game executable or saves. Only the Japanese
release with update v96 works: the recompiled code is built from the Japanese executable, and
Cha-Cha JP checks the game at start. For the US or European game, use Cha-Cha (Cha-Cha.exe).

Cha-Cha is free software under the GNU GPL v3.0 (LICENSE.txt); the source is on GitHub.
Third-party licences are in the licenses folder. Monster Hunter is a trademark of Capcom;
Cha-Cha is a fan project, not affiliated with Capcom or Nintendo.
