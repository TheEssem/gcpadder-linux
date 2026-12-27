# gcpadder-linux (rumble fork)

Userspace Linux driver for the Wii homebrew application [GCPadder](https://github.com/InvoxiPlayGames/GCPadder), originally by InvoxiPlayGames.

This is a fork of [TheEssem's gcpadder-linux](https://github.com/TheEssem/gcpadder-linux).

## What's new

- Analog rumble
- Analog triggers (`ABS_Z` for L, `ABS_RZ` for R)
- The Wii's IP can be passed as an argument
- No more libevdev, it uses `uinput` directly

If you used the old version, you may need to remap your controller once.

## Requirements

- A modded Wii running GCPadder in network mode
- For rumble, the Wii app from [my GCPadder fork](https://github.com/nameisanam/GCPadder). Update the app and this driver together.
- `g++` (on Arch-based distros it comes with `base-devel`)

## Building

```sh
g++ -O2 -o gcpadder main.cpp
```

## Running

Start GCPadder on the Wii, press A for network mode, then run this with the IP shown on the Wii:

```sh
sudo ./gcpadder <wii-ip>
```

Without an argument it uses the `IP_ADDR` value in `main.cpp`, so you can edit that and rebuild if you don't want to type it every time.

## Testing rumble

Install `linuxconsole`, find the event number of "Nintendo GameCube Controller" in `/proc/bus/input/devices`, then run:

```sh
sudo fftest /dev/input/eventN
```

## Credits

Original driver by TheEssem. The changes in this fork were mostly written by Claude, and reviewed and tested by me.
