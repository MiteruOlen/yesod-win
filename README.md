# Yesod (Windows)

A screen overlay that progressively censors your display with a mosaic, like
the Yesod suppression in *Lobotomy Corporation*.

The Linux/KDE version is at https://github.com/MiteruOlen/yesod

## Keys

| | |
|---|---|
| `Ctrl+Win+=` | more censorship |
| `Ctrl+Win+-` | less |
| `Ctrl+Win+0` | off |
| `Ctrl+Win+Esc` | quit |

## Install

Download `yesod.exe` from Releases and run it. No installer, no dependencies.

**Windows will warn you.** The exe is unsigned, and it captures the screen and
hides itself from capture — which is exactly what a screen-recording trojan
does. Click More info → Run anyway if you trust me, or build it yourself from
source below.

## Build

Cross-compiled from Linux with MinGW-w64:

```
sudo pacman -S --needed mingw-w64-gcc cmake
cmake -B build -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

## Notes

Single monitor only (uses the primary output). Tested on Windows 11 Home.
The mouse cursor is not pixelated — Desktop Duplication delivers it separately.
UAC prompts appear over the effect; that's Windows protecting the secure desktop.

Written collaboratively with Claude (Anthropic). The C++ and HLSL are largely
AI-generated; design, testing and debugging are mine.

## License

GPL-2.0-or-later.
