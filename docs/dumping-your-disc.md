# Dumping Your Own Disc

How to make an image of your own Castlevania: Curse of Darkness disc (original Xbox, USA) and check that it is an
untouched copy. `tools\rip_disc.ps1` does the ripping and the checking. The image stays on your PC: it goes to
`ISO\Disc dump`, which git ignores, and nothing from your disc is ever committed.

## Why a normal PC drive is not enough

An Xbox disc is laid out so that a PC sees only a small DVD-Video partition at its start (the "this disc is for the
Xbox" message). The game partition after it is unlocked only by the console's drive, after it has checked the disc's
security sectors. A stock DVD or Blu-ray drive cannot read it, however the software asks. You need one of these:

| Hardware | What you get | Notes |
| --- | --- | --- |
| A DVD drive flashed with **Kreon** firmware | The whole disc, matching Redump | The best way: fast, and what Redump prefers. |
| A Blu-ray drive flashed with **OmniDrive** firmware | The whole disc, matching Redump | Newer; a drive you can still buy. |
| A **modded Xbox** with an FTP dashboard | The game's files (a folder) | No Redump match, but `default.xbe` can be checked. |
| A stock Xbox 360 drive with custom firmware | The whole disc | Slow and fiddly; not recommended. |

### Kreon drives

Old Samsung and Toshiba DVD drives from around 2006 to 2008. These models take the Kreon firmware
(from [Redump's drive list](https://wiki.redump.info/index.php?title=Optical_Disc_Drive_Compatibility:_Xbox_(original)_%26_Xbox_360),
which also has the firmware downloads):

| Maker | Models |
| --- | --- |
| Samsung (TSSTcorp) | SH-D162C, SH-D162D, SH-D163A, SH-D163B (and SD-M2012C, likely) |
| Toshiba | TS-H352C, TS-H352D, TS-H353A, TS-H353B (the same drives under another name) |

- Read the model off the label by its **Ver.** letter; the H/W letter does not matter.
- Used ones are sold on eBay, sometimes already flashed ("Kreon drive"). An internal drive works on a USB to SATA or
  IDE adapter.
- To flash one yourself: download the firmware for your exact model and `sfdnwin.exe` from the Redump page above, run
  `sfdnwin.exe -nocheck` in that folder, pick the drive and the `.bin`, flash, and restart the PC.
- Some SH-D163B and TS-H353B drives have a firmware fault reading the security sectors: if the rip fails there, run
  again with `-KreonPartialSS`.
- Uninstall Alcohol 120% if you have it: its driver is known to break Xbox dumps.

### OmniDrive

[OmniDrive](https://github.com/RibShark/OmniDrive) is firmware for Blu-ray drives built on the MediaTek MT1959 chip by
Hitachi-LG, such as the **ASUS BW-16D1HT** (desktop) and the **LG BU40N** (slim). It reads Xbox discs, and redumper
detects it and uses it on its own. [Redump's OmniDrive page](https://wiki.redump.info/index.php?title=OmniDrive) lists
the drives that take it.

Buying one: the same model name can hide an older drive that cannot be flashed, so read the SVC code on its sticker.

- Desktop LG drives (WH16NS40, BH16NS40 and the like) must be newer ones: SVC code NS50 or NS52, not NS40.
- The bare slim BU40N and BU50N work.
- The external LG BP60NB10 needs SVC code NB10 or NB12.
- A drive made before 2015 does not work.

Flashing it, which can ruin the drive if it goes wrong, so read Redump's page first:

1. Get OmniDrive v1.0.4's prebuilt firmware (linked from Redump's page): the **ASUS 3.02** one for a desktop drive, the
   **BU40N 1.00** one for a slim drive. The wrong one can brick the drive.
2. Flash it with redumper, the copy `rip_disc.ps1` puts under `.local\redumper` or your own. For a slim drive at E:, with
   the name of the file you downloaded:

   ```powershell
   .\redumper.exe flash::mt1959 --firmware=HL-DT-ST_BD-RE_BU40N_1.00_OmniDrive.bin --drive=E:
   ```

   Keep the drive connected and powered until it is done. If redumper refuses the drive's model, stop and ask on Redump's
   forum: do not add `--force-flash`. (OmniDrive's own page still names `sdftool` from MakeMKV for flashing, and says
   redumper cannot put one model's firmware on another; Redump's newer page recommends redumper.)
3. Wait a minute, then unplug an external drive and plug it in again, or restart the PC for an internal one.
4. redumper prints `OmniDrive 1.0.4` when it rips with the drive.

### A modded Xbox

A softmodded or chipped Xbox with a dashboard that runs an FTP server (XBMC4Xbox and UnleashX both do) can copy the
disc's files to the PC:

1. Put the disc in the Xbox and connect it to your network.
2. With an FTP program (FileZilla, say) log in to the Xbox's address (user and password `xbox` on most dashboards).
3. Copy everything on the disc (the Xbox's `D` drive) to a folder on the PC: `default.xbe` and the `data`, `movie` and `sound`
   folders.

This gives the game's files, not an image of the disc, so it cannot be compared with Redump's dump. The script still
checks `default.xbe`, which is what the port builds from. The folder plays as it is; with
[extract-xiso](https://github.com/XboxDev/extract-xiso) the script also packs it into an `.iso` (an xiso).

## Running the script

From the repository's folder, in PowerShell:

```powershell
# a Kreon or OmniDrive drive, here E: (open PowerShell with "Run as administrator")
powershell -NoProfile -ExecutionPolicy Bypass -File tools\rip_disc.ps1 -Drive E:

# files copied off a modded Xbox
powershell -NoProfile -ExecutionPolicy Bypass -File tools\rip_disc.ps1 -Folder "D:\xbox\Castlevania"
powershell -NoProfile -ExecutionPolicy Bypass -File tools\rip_disc.ps1 -Folder "D:\xbox\Castlevania" -ExtractXiso C:\tools\extract-xiso.exe

# an image you already have
powershell -NoProfile -ExecutionPolicy Bypass -File tools\rip_disc.ps1 -Iso "ISO\Disc dump\Castlevania - Curse of Darkness (USA).iso"
```

With `-Drive`, the script uses [redumper](https://github.com/superg/redumper), the tool Redump uses. When redumper is
not on the PATH and not given with `-Redumper`, the script downloads its newest Windows build from GitHub into
`.local\redumper` (git-ignored), checking the size and SHA-256 GitHub gives. It then rips the disc with 100 retries per
bad sector into `ISO\Disc dump\Castlevania - Curse of Darkness (USA).iso`, beside redumper's `.log`, `.dmi`, `.pfi` and
`.ss` files. A rip takes about 20 to 40 minutes. Clean the disc first.

Other options: `-Out <folder>` for another place, `-Retries <n>`, and `-Overwrite` to rip again over an earlier dump.

## What the check means

The script compares the image with Redump's dump of the release, and its `default.xbe` with the one the README lists:

| | Size | SHA-1 |
| --- | --- | --- |
| Redump, USA disc | 7,825,162,240 bytes | `DA14B42B84CE62AC610AA0E103938FD0BB5C1DB5` (MD5 `C076C2B37C0165CB9EA73C44AB7C70A6`, CRC32 `DD38DE06`) |
| `default.xbe`, USA | 7,352,320 bytes | `423BC19B7CED263570DCE5E7CD5D81954DFBE13C` |

The Europe disc's hashes are in the script as well, and it says so when it sees them.

- **Matches Redump's USA dump**: a perfect copy of the disc. Exit code 0.
- **`default.xbe` matches, the image does not**: the game is untouched, but the image differs elsewhere, as in the
  security sectors or the video partition (another tool, or a scratch). It plays the same.
- **The USA size, other bytes**: the xbe has been patched (the old widescreen patch, say) or read badly. The build
  refuses the old 16:9 patch.
- **No Xbox game partition**: the drive read only the video partition, so it has no Kreon or OmniDrive firmware.

## Playing from the clean copy

Put the `.iso` alone in `assets` (move the extracted files that are there now somewhere else first). The build
extracts it on its next run, as with any disc image, and a release build does the same on its first start.
