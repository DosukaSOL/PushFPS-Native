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

## When a file begins

An encoder is opened on a thread of its own, and a file begins with the first frame that comes after its
encoder is ready. Opening one takes tenths of a second (seconds, the first time on a PC). Until this was
so, the thread that writes the files opened the encoder between two frames, and the frames that came
meanwhile had nowhere to go: every recording had a hole just after its first frames, and the instant
replay lost frames wherever two of its pieces met.

- A recording, and a comparison clip, begin a moment after they were asked for. Their clocks (the time
  shown, a clip's set length, a marker's time) count from the first frame in the file. A marker set
  before that frame is written at 0:00.
- The instant replay opens its next piece's encoder a moment before the piece being written is long
  enough; the one ends and the other begins with the same frame. Saving the replay waits for the next
  piece's encoder in the same way (a second at most), so nothing is missing in the replay after a save.
- A recording or a clip that is stopped before its first frame saves nothing, and says so.
- When the first file cannot be started, the recording is not shown as running and the note says why.
  When the replay cannot start a file it tries again after a minute.

## A recording in parts

"A new file every" so many minutes, "or when a file reaches" so many gigabytes, whichever comes first
(Recording, under *Files and encoder*). The next part's encoder is opened a few seconds ahead; the part
being written ends with one frame and the next begins with that same frame, and sound is cut at the same
moment, so nothing is missing or twice between two parts. The first part keeps the recording's name; the
others are `... part 2.mp4`, `... part 3.mp4`. Each part is finished and reported like a recording of its
own (the table below), and has its own markers file with times counted from its own start.

- No part is shorter than two seconds.
- A file's size is asked of the file once a second, so a part passes its size by up to a second's worth.
- When the next part cannot be started (no free name, the encoder refuses), the recording goes on in the
  file it has, and a note says so.

## What the encoder is asked for

| Picture quality | The encoder gets |
|---|---|
| Smaller files | Half the standard bit rate |
| High | The standard bit rate (about 0.3 bits a pixel; it may rise to twice that for a moment) |
| Best | Constant quality, level 85 of the encoder's scale |
| Near lossless | Constant quality, level 95 |

Under *Files and encoder* the encoder can be set by hand instead: a bit rate of your own (2 to 160
Mbit/s), the same held constant, or constant quality at a level from 50 to 100; the seconds between
keyframes; the encoder's speed (faster, balanced, better); and the sound's bit rate (96, 128, 160 or
192 kbit/s). The game's log says what each file's encoder was asked for.

Not every encoder takes every setting. One that refuses the keyframe spacing or the speed is opened
again without those two; one that refuses the rate control too records with its own settings. Either
way the file is made, the log says "the encoder refused part of it", and a note says so once.

Comparison clips have the same three picture qualities they always had (standard, high, near lossless),
their own sizes and lengths, and a switch for the two labels.

Not there: MKV files, a vertical copy made beside a wide recording, and HDR video (videos are SDR).

## Room on the drive

Every few seconds the recorder asks how much is left on the drive each open file is written to.

- Less than ten minutes' worth at the recording's bit rate, or less than 2 GB: a note says how much is
  left, once.
- Less than half a minute's worth, or less than 300 MB: a recording or a comparison clip is stopped and
  saved, while there is still room to finish its file, and a note says why. The instant replay is switched
  off, which frees what its pieces take; it comes back by itself once there is room (it is tried again
  after a minute).

Making the standard MP4 at the end needs room for the file a second time for a moment. When there is not
that much, the recording is kept as it was written (the table below).

The instant replay cannot grow without end: it keeps the pieces that hold the length you set and one more,
at the recording's bit rate.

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
  taken; the drive taken for nearly full a second into a recording (it stops by itself, is saved and
  plays) and under the instant replay (it goes off and its pieces are gone). Each file that is kept is
  decoded and compared with the test scene.
- The same step records near lossless, at a constant bit rate with keyframes two seconds apart and the
  faster encoder setting, and at a quality level of its own, and reads in the game's log what the encoder
  was asked for (and whether this machine's encoder took it); makes a comparison clip without labels and
  checks that the corner a label stands in is the scene; and records in parts, by time and by size: each
  part but the last is decoded, and the scene's moment in its first frame must follow the moment in the
  last frame of the part before with nothing between.
- `tests/unit/CoreTests.cpp`: what the encoder is asked for from every combination of the settings, when a
  part ends and when the next one's encoder is opened, the parts' names.

Not tested: a disk that is really full or really fails, a virus scanner holding a file, a network folder,
recordings longer than a few seconds, and any graphics card's own encoder (the build machine has Windows'
software encoder only: which of the settings above a card's encoder takes is not known from it).
