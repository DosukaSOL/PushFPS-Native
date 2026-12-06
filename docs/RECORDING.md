# Recording: what happens to a file, and what you are told

This document says how a recording, a comparison clip and a saved replay become the file in your
recordings folder, what is kept when a step fails, and how that is tested. The steps are
`src/record/RecordFinish.h` (plain C++, tested on its own); `src/record/Recorder.cpp` runs them on the
real folder.

## Three rules

1. **Nothing that was recorded is deleted before something at least as good is there and opens.**
2. **Nothing that is not this recording's is written over, renamed or deleted.** A name that is taken is
   left alone and the next one is used (`name (2).mp4`, up to 99). A rename never replaces a file.
3. **"Saved" is only said of a file that is there and opens**, under the name it really has. Opening means:
   Windows' own reader opens it as a video and reads its first frame.

## The names one recording goes by

| Name | What it is |
|---|---|
| `PushFPS Native <date> <time> <game>.mp4` | The finished file. |
| `... (recording).mp4` | What the encoder is writing: a fragmented MP4, which plays up to its last few seconds even if the game ends abruptly. A file of this name left in the folder is a recording whose game crashed or was ended: it plays in most players. |
| `... (finishing).mp4` | The standard MP4 being made from it when the recording stops. It gets the finished name only after it has been opened. |
| `... (unfinished).mp4` | Kept, and not known to be whole: the encoder could not finish the file, or the file does not open. |

A new recording starts under a name that neither a file nor another recording's working files have.

## When a recording stops

1. The encoder closes the fragmented file.
2. A standard MP4 (every editor reads it) is made from it under the finishing name.
3. That file is opened. Only then is it renamed to the finished name, and only then is the fragmented
   file deleted.

| What goes wrong | What you have afterwards | What you are told |
|---|---|---|
| The standard MP4 cannot be made (the disk is full, Windows refuses) | The fragmented file, under the finished name; the half-made standard file is taken away | "Saved", and a note that it is saved as it was written, with the reason |
| The standard MP4 is made and does not open | The same | The same |
| The finished name has been taken since the recording began | The recording under the next free name; the other file untouched | "Saved" with the name it has |
| The file cannot be renamed | The file under its working name | "Saved" with that name |
| The fragmented file cannot be deleted afterwards | Both files | "Saved" |
| The encoder could not finish the file | What it wrote, as `... (unfinished).mp4` | "Not saved", the reason, and the file's name |
| The fragmented file itself does not open | It, as `... (unfinished).mp4` | "Not saved", the reason, and the file's name |
| No frame was recorded | Nothing (the empty working file is removed) | "Not saved: nothing was recorded" |
| The game is closing with a recording larger than 512 MB | The fragmented file under the finished name (making the standard one would hold the game open) | A note that it is saved as it was written |

A note is shown in the game for a few seconds and stays in the menu's Recording tab; the game's log has
the same words.

## Saving the replay

The newest pieces are joined under the finishing name, the result is opened, and then renamed. A piece
that cannot be read is left out (the replay then starts at the first piece that can). When the join
fails, nothing is called saved, nothing half-made stays, and the pieces are untouched: the save can be
asked for again.

## How this is tested

- `tests/unit/RecordTests.cpp` runs the steps on a folder in memory for eleven situations (an ordinary
  recording, other recordings beside it, the name taken, the next name taken too, files under the working
  names, the game closing, an encoder that failed, a file that does not open, no frame). For each, every
  single file operation fails in turn, every pair fails, and six thousand rounds fail at random. After
  every run: no file that is not this recording's has changed, what was recorded is still somewhere and
  the result names it, and nothing is called saved that does not open. Also under AddressSanitizer and
  UBSan.
- The build (Windows' software renderer, Windows' own encoder and reader) records through the test game
  with each of these made to happen for real on disk: the standard file cut in half and reported failed;
  the standard file cut to a thousand bytes and reported fine (found by opening it); renames refused; the
  encoder reported as failed; another program's file planted under the recording's name; a comparison
  clip; a replay with its first piece cut to 64 bytes; a replay whose join fails; a replay whose name is
  taken. Each file that is kept is decoded and compared with the test scene.

Not tested: a disk that is really full or really fails, a virus scanner holding a file, a network folder,
and recordings longer than a few seconds.
