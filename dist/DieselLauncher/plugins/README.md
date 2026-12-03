# Plugins

A plugin is a small .ini file in this folder - or a folder with a plugin.ini inside, next to its scripts.
It can add actions to a game's menu (right-click > Plugins) and run things before or after a game starts.
Switch plugins on or off in Settings > Plugins. After editing a file, press "Reload plugins" there.

## Format

```ini
[Plugin]
Name=Save backup
Description=Copies the save folder before each start
Author=you
Version=1.0

[Action1]                     ; up to Action20
Name=Back up saves now
When=menu                     ; menu (game menu > Plugins), before (game start), after (game closed)
Run=backup.bat                ; .exe .bat .cmd .ps1 .lnk - relative to the plugin's folder, or a full path
Args="{dir}" "{name}"
Games=*                       ; * = all, or a list: steam; epic; gog; ea; ubisoft; nonsteam; 489830 (Steam app id); Skyrim* (name); key:steam_489830
Wait=1                        ; before: wait until it has finished (at most 60 s) before the game starts
Hidden=1                      ; no window
```

Placeholders in Run and Args: {name} {dir} {exe} {appid} {key} {store} {profile} (launch profile name) {launcher} {plugin} (the plugin's folder)

## Example: save backup

`plugins\save-backup\plugin.ini`

```ini
[Plugin]
Name=Save backup
Description=Zips a game's save folder before each start
Version=1.0

[Action1]
Name=Back up saves
When=before
Run=backup.ps1
Args="{name}"
Games=Skyrim*; Fallout*
Wait=1
Hidden=1
```

`backup.ps1` lives next to `plugin.ini` and receives the game's name as its first argument.
