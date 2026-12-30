# TapeMZ! - Graphical Interface Manual

Application version: 0.2.0. Part of the [TapeMZ](https://github.com/michalhucik/TapeMZ) project.

> **Warning:** Always work with a copy of the tape file, never with the original. The author provides no warranty and is not
> liable for lost or damaged data. The program is distributed under the GPLv3 license.

TapeMZ! opens tape images and recordings for Sharp MZ computers and the ZX Spectrum. It shows their contents, plays them,
edits them, converts them between formats and helps to read damaged recordings.

The screenshots show small tapes made only for this manual. A list of shortcuts and a short guide in the language of the
program are available inside it under F1 and Shift+F1.

## 1. Starting the Program

Run `tapemz` (`tapemz.exe` on Windows). Open files with the **Open** button, by dropping them into the window or as arguments:

```
tapemz [--new-process] [--video-driver auto|windows|x11|wayland] [file ...]
```

| Option | Meaning |
|--------|---------|
| `--new-process` | Starts a separate program even if TapeMZ! is already running. |
| `--video-driver D` | Selects the video driver. On Linux separate system windows are available only with `x11`, also through XWayland. With `wayland` the tapes stay inside the main window. |
| `--` | End of options, everything after it is a file. |
| `--version`, `--help` | Prints the version or the usage and exits. |

Another start passes its files to the running program that uses the same settings folder. **File > Duplicate Process** opens
a separate program.

The file dialog starts in the folder you confirmed last, when saving in the folder of the last save, otherwise of the last
open. The first time it starts in the working folder of the program, and when that is the root of a disk (on macOS after
opening from Finder), in the Documents folder.

### 1.1 Supported Files

| File | What you can do with it |
|------|-------------------------|
| MZF, M12, MZT | Sharp MZ programs. View, edit, play, convert. |
| TMZ, TZX | Tape images made of blocks. Some TZX blocks are available for inspection only. |
| TAP | ZX Spectrum tapes. The extension alone does not identify the format, the contents decide. |
| WAV | Recordings. Playback, markers, conversion to TMZ and recovery. A build with libsndfile opens other audio formats too, for example FLAC. |
| BIN | Binary data for creating an MZF or a ZX TAP. |
| ZIP | Choose a tape inside the archive. The archive stays unchanged, save the working copy separately. |
| tmzsession | Saved work on a recording: selection, markers and detection settings. |

A document can have up to 128 MiB and 262144 entries. For a larger WAV recording, Open offers a range.

## 2. The Window

![Start screen](img/gui-empty.png)

The menu and a toolbar with the most common commands are at the top, the panels of the open tape on the left, the selected
panel in the middle and the playback controls at the bottom. The status bar shows the result of the last operation and
information about the tape.

![Blocks of a TMZ tape](img/gui-records.png)

Switch panels with the mouse or the keyboard:

| Key | Panel | Purpose |
|-----|-------|---------|
| Ctrl+1 | Info | Summary of the file and the selected entry. |
| Ctrl+2 | Records, Blocks for TMZ and TZX | The list of contents and work with it. |
| Ctrl+3 | Signal | Waveform, playback, range selection. |
| Ctrl+4 | Report | Issues found by the check. |
| Ctrl+5 | Hexdump | Bytes of the file and their editing. |
| Ctrl+6 | Edit | Order, timing, inserting blocks, splitting into sides. |
| Ctrl+7 | Recovery | Reading programs from a WAV recording. |
| Ctrl+8 | Export | Conversion to another format. |
| Ctrl+9 | Emulator | Trying a copy of the tape in an emulator. |
| Ctrl+D | Compare | Differences between tapes and duplicates. |
| Ctrl+L | Control flow | Jumps, loops and branches in TZX and TMZ. |

Panels that make no sense for the open file are not listed.

## 3. Records and Blocks

A click selects an entry, Ctrl and Shift extend the selection, Ctrl+A selects all visible entries. Nothing is selected after
opening, the bar on the left only marks the current row. The inspector on the right shows details, drag its edge to resize it.

- **Get MZF** (Ctrl+E) saves a program to its own file, **Put MZF** (Insert) adds one to the tape.
- MZF, M12 and MZT files dropped onto a row of the list are inserted into the tape. While dragging, the list marks the
  boundary between rows where they go. The **Put MZF** window shows the position, the arrows change the order of the files,
  **Preview combined tape** prepares the result and **Insert at** (at the end **Append**) confirms it. **Open separately**
  and **Add to batch** leave the tape unchanged. Inserting works only in an unsorted and unfiltered list, otherwise the
  files open as when dropped onto the window.
- **Remove** (Del) asks first. Ctrl+Z restores the whole selection in one step.
- **Rename**, the F2 key, changes the name of a program.
- A double-click on a program in an MZF or MZT saves it to a file, on a TMZ or TZX block it shows the bytes. Enter always
  shows the bytes.
- Ctrl+F moves to the filter. Click a column heading to sort, again to reverse and once more to return to tape order.
- **Encoding** changes only how names in the Sharp character set are displayed, not the data on the tape.

**Moving and copying.** Drag rows to change their order on the tape. Dragging to another tape copies the entries, holding Ctrl
moves them. Ctrl+C and Ctrl+V work too. Select whole groups and loops.

**BASIC and machine code.** The View menu has **BASIC listing (1Z-016)** for programs of type 05h and **Z80 disassembly**.

## 4. Signal and Playback

![Signal of a whole tape](img/gui-signal.png)

**Prepare signal** creates the sound of the whole tape. Press Space or **Play** to listen. The numbered vertical lines mark
the beginning of each entry.

- Drag to select a range, Ctrl + wheel zooms and Shift + wheel scrolls.
- A double-click selects the interval between markers or entry boundaries.
- Volume and mute affect only listening, not the export.
- Instead of listening, you can send the tape to a Sharp computer, see section 5.
- If the tape contains a stop, playback waits for **Resume**.

A long tape is prepared in memory as a whole, up to 256 MiB of audio.

## 5. Line to a Sharp Computer

A PC and a Sharp MZ or ZX Spectrum computer can be connected with two audio cables: one from an output of the PC to the
computer, the other from the computer to an input of the PC. TapeMZ! then sends a tape straight to the computer and records
from it. Audio devices you do not use for anything else work best, so that the sound of other programs does not get onto
the line.

### Setup

**File > Settings** (Ctrl+,), section **Audio**:

| Item | Meaning |
|------|---------|
| Output to computer | The device with the cable to the computer. |
| Output level | Level of the signal being sent, 100% by default. |
| Invert output polarity | Inverts the polarity of the signal being sent. |
| Test tone | Plays a one-second 1 kHz tone to the output with the chosen level and polarity. |
| Input from computer | The device with the cable from the computer. |
| Invert input polarity | The default polarity for recording. |
| Listening device | Speakers or headphones for Listen and for monitoring. |

- A meter of the input runs while Settings are open. It shows both channels and the number of samples at the limits of
  the range.
- The chosen values can be tried at once, **Save** stores them.
- Devices with the same name are numbered in the list, for example `Line (2)`. If their number changes, choose the device
  again.
- A stored device that is missing stays in the list marked as unavailable. The program never replaces it with another one
  and does not switch to the speakers when it is disconnected during playback. After connecting it, just press **Play**
  again, there is no need to choose the target. **Refresh devices** updates the list in Settings.
- The line should not be the default audio device of the system. If it is, Settings show a red warning that the sounds of
  other programs will reach the line. Listen and monitoring then do not start on the default device and you need to choose
  a specific listening device.

### Sending a Tape to the Computer

In the bottom bar or at the end of the Signal panel (**Playback output**) choose **Listen** or **Send to computer**.

- Listen plays to the listening device, the volume slider and mute apply to it.
- Send to computer plays to the line with the level and polarity from Settings. Both are read when playback starts and do
  not change while sending, not even on repeat or seek. A change applies after you pause or stop.
- Level and polarity never change exported files or the data of the tape.
- The target belongs to the open tape, it is not saved and a new tape starts with Listen.
- The whole part up to the nearest stop is queued for the audio device as soon as playback starts. Moving a window or
  a short freeze of the program therefore does not interrupt sending. If the sound still ran out early, the program stops
  sending and reports that it was interrupted.
- In a narrow window the sending level, the Monitor button and its volume are in the Signal panel instead of the bottom
  bar.
- Only one tape sends to the line at a time. Recording and the test tone cannot start while sending.
- If the line is not set or the device is missing, the program offers **Open Settings**.

### Recording from the Computer

**File > Record audio** (Ctrl+R). The dialog preselects the input of the line and its polarity and shows the level of the
signal before you choose a file. Another source chosen in the dialog then applies to this recording only. Without a set line
input the dialog offers the default recording device, and a source you choose stays selected for later recordings until the
program ends.

- **Invert polarity** is written into the WAV file. Do not invert the polarity again when decoding. The option cannot be
  changed while recording.
- The program asks the system for the input without audio processing (noise suppression, automatic level) if it runs with
  the SDL library 3.4 or newer. With an older one it does not ask. Whether the driver honours it depends on the system and
  the device.

### Monitoring the Line

The **Monitor** button plays to the listening device. What you hear depends on the place:

- in Settings and in the recording dialog the input from the computer,
- in the player (the bottom bar or the Signal panel with the Send to computer target) the signal being sent, only while it
  plays. The input from the computer is not heard there.

Monitoring is always off after the program starts.

- The button is lit as long as you want monitoring and it can always be switched off. The text below it, in the player the
  tooltip of the button, says whether it is actually playing.
- The slider at the button sets the monitoring volume, 25% by default. It is not saved and does not change the sending level
  or the recording. If the slider does not fit into the bar, find it in the Signal panel.
- The sound is delayed and not exact.
- You cannot monitor to the output of the line, the listening device must be a different one.

### Tips

- Set the output of the PC as high as possible, both in the system and in the program. If loading on the computer fails, try
  the other polarity.
- The program sends the high level of the signal as a positive sample. This is how the READ input of the MZ-800 reads
  it with switch 4 of the system switch in the ON position (measured on an MZ-800). In the OFF position the computer
  inverts the signal from the jack, so turn on Invert output polarity. A sound card or a cable can invert the polarity
  as well.
- The program cannot set the input sensitivity, use the sound settings of the system.
- Behaviour with real devices depends on the sound card and its driver. The program does not reserve the devices, other
  programs can still use them.

## 6. Report

![An issue in the Report](img/gui-report.png)

The program checks every tape after opening and after each change. The Report lists incomplete and damaged entries,
a double-click shows the related bytes. A checksum mismatch identifies only the checked range, not the damaged byte. The
structure check does not guarantee that the tape will load on a real computer.

The report can be saved to a file.

## 7. Hexdump

![Hexdump of the selected block](img/gui-hexdump.png)

**Selection** shows only the current entry, **Entire file** includes the container header. Ctrl+G goes to a file offset,
Ctrl+F finds bytes or text and F3 continues to the next match. A question mark in a pattern stands for any digit, for example
`A? ?? ?F`.

**Editing bytes.** The pencil in the toolbar turns editing on. Type hex digits, the Tab key switches to characters. Headers,
structure and checksums are locked. Ctrl+Enter writes all changed bytes to the tape as one undo step. Saving the file writes
them too.

## 8. Editing a Tape

![The Edit panel](img/gui-edit.png)

The panel changes the order of entries, their timing and parameters, inserts pauses, groups, loops and other blocks, splits
a tape into two sides and joins tapes. What can be changed depends on the format and the type of the selected entry.

**New Tape** (Ctrl+Shift+T) creates an empty TMZ 1.1 or TZX 1.20, an MZF from a binary file or data for BASIC.

## 9. Saving

All changes happen in memory, the file on disk changes only when you save. Ctrl+Z and Ctrl+Y undo and redo changes.

- Ctrl+S saves in place without asking.
- If another program has changed the file, you can cancel, save elsewhere or overwrite it.
- **Save As** continues with the new file, **Save Copy As** keeps the original open.
- A file open in another window is never replaced.
- F5 reloads the file from disk and clears the undo history.

The program first writes to a work file next to the target, for example `kazeta.tmz.tapemz-part`, and replaces the
target only after the whole write. When a crash or a disconnected drive interrupts the write, the work file stays and
may hold incomplete data. Saving again under the same name is refused and the message names the work file. Check it
and delete it, or save under another name. On Linux and macOS, on volumes without hard links (FAT, exFAT), a new
file first takes its name with an empty file. After an interruption at that moment an empty file may also remain
under the target name.

The program asks before closing an unsaved tape. On exit it lists all unsaved tapes together.

## 10. Export

![Export to audio with the result](img/gui-export.png)

The target can be audio (WAV), TMZ 1.1, TZX 1.20, MZT, MZT with speeds for UniCMT or ZX TAP. **Preview export** (Ctrl+Enter)
prepares the result and shows its size, duration and warnings about what the conversion loses. Only then can it be saved.
The source file stays unchanged.

The JSON export report records the hashes of the input and the output and the settings used.

## 11. Recovery from a Recording

![Result of analyzing a recording](img/gui-recovery.png)

1. Open a WAV recording or make one with **File > Record audio** (Ctrl+R, see section 5). Keep the original recording.
2. In the Recovery panel press **Analyze all**. To use only a part, select it in the Signal panel first.
3. Check the Header and Body columns. In the screenshot the first copy of the program has a gap in the signal and the program
   used the second copy, which Sharp MZ computers save on the tape.
4. Confirm that you have reviewed the results and open them as TMZ or save them.

If the analysis finds nothing, try inverting the polarity, choosing the other channel or turning on the Schmitt trigger with
the value 0.25 in the detection settings. Recovery can also save incomplete programs and fills missing data with zeros,
always verify such a result.

Markers and detection settings are kept in a session (`.tmzsession`) saved next to the recording.

## 12. Compare

![Comparing two tapes](img/gui-compare.png)

Compare finds duplicates on one tape or compares two open tapes entry by entry. Choose the other tape in the list at the top.

## 13. Batch Conversion

![Batch conversion](img/gui-batch.png)

**File > Batch conversion** (Ctrl+B) converts many files at once. Add files or a folder, choose the target and the output
folder and prepare the preview. You see all output paths before you start. The batch never replaces existing files and reads
the versions on disk, so save pending changes first.

In the output name, `{stem}` is the source name without its extension, `{index}` is the order starting at 1 and `{side}` is the
side of the cassette.

**Index collection** builds a searchable list of the programs on all added tapes instead of converting them.

## 14. Labels and Emulator

**File > Cassette labels** (Ctrl+Shift+P) saves a label with the list of programs as HTML for printing. Print at 100%.

The **Emulator** panel inserts a copy of the tape into the mz800emu emulator, which must be installed separately. Use only an
emulator you trust. A successful test does not guarantee that the tape will load on a real computer.

## 15. More Windows

Ctrl+N opens another window. Commands in the View menu move tapes between windows and Ctrl+P finds an open tape by name.
Closing the main window quits the program.

**View > Reset layout** brings the windows back to the screen and restores their widths.

## 16. Settings

![Settings](img/gui-settings.png)

**File > Settings** (Ctrl+,) selects the language, the size of the interface from 75 to 150%, the encoding of names and how
tapes open. Recent files and folders are remembered after exit, you can turn that off here. The **Audio** section sets up the line
to the computer (see section 5). **Restore defaults** resets the audio devices too.

The settings are stored in `desktop.conf` in the folder shown in the dialog. On Windows it is usually
`%APPDATA%\SharpMZ\TapeMZ`, on Linux `~/.local/share/SharpMZ/TapeMZ` (`$XDG_DATA_HOME/SharpMZ/TapeMZ` when
`XDG_DATA_HOME` is set) and on macOS `~/Library/Application Support/SharpMZ/TapeMZ`. Set the environment variable
`TAPEMZ_CONFIG_DIR` to use another existing folder.
A damaged settings file is renamed to `desktop.conf.bad` and the program continues with default settings. Earlier
such files are kept as `desktop.conf.bad.2` to `desktop.conf.bad.10`.

## 17. macOS

On macOS use Cmd instead of Ctrl. Menus, button tooltips and the Keyboard shortcuts list show it as ⌘.
In the file dialog, ⇧⌘. (period) shows names starting with a dot, as in Finder, while ⌘H hides the program.
`make portable-mac` builds the application `TapeMZ.app`. It is not signed with an Apple developer certificate, so the
system blocks it after download. The enclosed `README-macOS.txt` explains how to allow it.

Open TMZ, TZX, TAP, MZF, MZT, M12 files and WAV recordings from the Finder with **Open With** or by dropping them on
the TapeMZ! icon in the Dock. TapeMZ! does not make itself the default application for these files, you can change
that in the Finder **Get Info** window. A file opens in an empty window, otherwise in a new one, and the window comes
to the front. When a question is open, the window with the question comes to the front and the file opens after
the question closes.

The settings are in `~/Library/Application Support/SharpMZ/TapeMZ` (see section 16).

## 18. Further Reading

- [Project overview](TapeMZ.md) - the TMZ format, libraries and tools.
- Command-line conversions: [mzf2tmz](tools-mzf2tmz.md), [tmz2mzf](tools-tmz2mzf.md), [tmz2wav](tools-tmz2wav.md),
  [wav2tmz](tools-wav2tmz.md).
- [TMZ 1.1 specification](tmz-v1.1-specification.md).
