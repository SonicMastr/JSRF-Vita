# PrepareGame: the game files for the PS Vita port

PrepareGame turns your own copy of *Jet Set Radio Future* (Xbox, NTSC-U) into the folder the PS Vita port reads.

You need your own copy of the game. This program holds and downloads no game data, and it uses no network.

## Use it

1. Double-click `PrepareGame.cmd` (or `PrepareGame.exe`, if you already have it). It needs Windows 10 or 11 and nothing else.
2. **Your copy of the game:** choose your disc image (`.iso`) or the folder extracted from it, or drop it on the window. The window says whether it is the right game.
3. **Where the files go:**
   - a Vita memory card connected over USB (in VitaShell): pick the drive, or
   - a folder on your PC. Afterwards copy the `data` folder in it to `ux0:` on the Vita.
4. Press **Copy files**. When it says **Ready**, eject the drive before you disconnect the Vita.

You get this:

```
data\jsrf\game\default.xbe
data\jsrf\game\Media\...
```

The port's shader bank is part of `JSRF-Vita.vpk`, so nothing else has to be copied.

The game's pictures of the Xbox buttons A, B, X and Y are replaced with the Vita's in the copy, where they are not there yet. If you copied the game files with an older version of this program, run it again with the same choices: it writes only the files that hold those pictures.

**If the copy stops** (cancelled, cable pulled, drive full), start it again with the same choices. Files that are already there and whole are skipped.

## What it checks

- The image holds an Xbox game partition. Extracted images ("XISO") and full disc dumps both work. Compressed images (CSO, CCI, ZIP, CHD and the like) have to be unpacked first. An ordinary PC DVD drive cannot read an Xbox game disc, so an image made with one does not work.
- `default.xbe` is an Xbox program of the right game (title number `0x5345000A`), and `Media` is there. A release for another region is copied only after a warning.
- Nothing is cut off: every file listed on the disc lies inside the image, and the image's file list makes sense.
- File names that could write outside the chosen folder are refused.
- The drive has room, before anything is written.
- Every file written is read back from the drive and compared with what was read from your copy (with the new button pictures in it).

It never changes your image or folder. In the target it replaces a file of the same name that differs, adds nothing else than the files above, never deletes anything it did not write, and needs no administrator rights. Each file is written under a temporary name (ending `.jsrf-part`) and renamed when it is whole.

## Command line

```
PrepareGame.exe --from <image or folder> --to <folder> [--check]
```

- `--to` takes a drive (`E:`) or a folder. The files go to `data\jsrf` in it. A folder that already is `data` or `data\jsrf` is used as that.
- `--check` writes nothing. It checks the source and, with `--to`, whether everything is in the target.

`PrepareGame.exe` is a window program, so a console does not wait for it by itself. In a batch file it does; in PowerShell pipe the output (`... | Out-Host`) to wait and to get `$LASTEXITCODE`.

| Exit code | Meaning |
|---|---|
| 0 | Ready |
| 1 | Something unexpected went wrong |
| 2 | Wrong command line |
| 3 | The source cannot be used: not found, not an Xbox image, damaged or cut off |
| 4 | It is another game |
| 5 | Not enough free space |
| 6 | Writing or checking the files failed |
| 7 | Cancelled |
| 8 | `--check`: files are missing or different in the target |

## Build and test

Only the C# compiler that is part of Windows is used (it knows C# 5).

```powershell
tools\prepare_game\build.ps1            # build\prepare_game\PrepareGame.exe
tools\prepare_game\build.ps1 -OutDir C:\somewhere
tools\prepare_game\tests\run.ps1        # build and run the tests
```

`PrepareGame.cmd` builds the program only when `PrepareGame.exe` is not there; after changing the sources, run `build.ps1`.

The tests make their own small disc images with invented content, so they need no game.

The sources in `src\`, by duty: `DiscImage` and `FolderSource` read your copy, `GameCheck` tells whether it is the game, `TargetLayout` says where files go, `Copier` copies and checks them, `ButtonPictures` puts the pictures of `buttons\` in the repository into the files that hold the game's own, `Job` is the whole run, `MainForm` is the window and `CommandLine` the command line.
