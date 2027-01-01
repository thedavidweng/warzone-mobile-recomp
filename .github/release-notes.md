## Download for macOS

For Macs with Apple Silicon and macOS 14.4 or later: download the `.dmg` below, open it and move the launcher to Applications. You also need your own copy of the official Warzone Mobile 4.5.2 APK. The download contains no game files.

macOS blocks the launcher the first time because it is not signed with an Apple developer certificate:

1. Open the launcher, then close the warning with **Done**.
2. Go to **System Settings > Privacy & Security**, scroll down to **Security** and select **Open Anyway**.
3. Confirm with **Open Anyway** and your password.

If macOS says that the launcher is damaged, or **Open Anyway** is missing, run this in Terminal and open it again:

```sh
xattr -dr com.apple.quarantine "/Applications/Warzone Mobile Recompiled.app"
```

## Download for Linux and Steam Deck

For x86-64 with GTK 4.14 or later and SDL2: download the `.AppImage` below, make it executable and open it. [Steam Deck](https://github.com/thedavidweng/warzone-mobile-recomp/blob/main/docs/launcher.md#steam-deck) explains how to add it to Game Mode. Nobody has reported playing on Linux yet.

