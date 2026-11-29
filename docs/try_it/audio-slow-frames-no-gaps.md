---
id: audio-slow-frames
row: | audio-slow-frames | Sound stays smooth at a low frame rate (bug fix) | Built game: Build Settings > Display > Frame rate cap > Custom 5; editor: View > Rendering > Frame rate limit > 5 FPS; scene `examples\spatial_audio` | New in this change; tested headless on Linux only, not heard on a real speaker |
---
## Sound stays smooth at a low frame rate (bug fix)

**What was wrong.** The game made its sound once a frame and kept only about 71 ms of it waiting for the sound card.
Below about 14 frames a second the card ran out between frames, so the sound came in short bursts with gaps (at 5 FPS:
71 ms of sound, then about 130 ms of silence, over and over). The built game, the web build and the editor's Play mode
all had it. Now one shared piece (`AudioFeed`) keeps more sound waiting when frames are slow (about 0.32 s at 5 FPS,
never more than 0.5 s) and goes back to about 71 ms when the game is fast again.

**Built game (OkaySpacePlayer).**
1. Open the editor, open or create a project, and open `examples\spatial_audio\spatial_audio.okayscene` (or any scene
   with a looping sound: add an Audio Source, give it a sound file, tick Loop and Play On Awake).
2. File > Build Settings (Ctrl+B) > Display page > **Frame rate cap** > **Custom**, type `5`.
3. Press **Build & Run**.
4. Listen. **Expected:** the sound plays smoothly with no gaps, even though the picture updates only 5 times a second.
   On the old build the same steps give a fast "chopping" of the sound (bursts about 5 times a second).
5. Put the cap back to Uncapped (or 60) and build again: the sound reacts to the game as quickly as before (no
   extra delay you can hear).

**Editor Play mode.**
1. Open the same scene. **View > Rendering > Frame rate limit > 5 FPS (test a slow game)** (new menu entry; 10 FPS is
   there too).
2. Press **Play** and listen. **Expected:** smooth sound, no chopping.
3. Set Frame rate limit back to **Off** when done (the setting is saved).

**Limit.** Frames slower than about a third of a second each (under 3 FPS, for example a long load hitch) can still
leave a short gap: the waiting sound is capped at 0.5 s so the sound never lags far behind the picture.

**Status.** Tested on Linux, headless: `tests/test_audio_feed.cpp` simulates 200 ms frames and checks the queue never
runs dry and never holds more than 0.5 s, and that 60 FPS keeps about 71 ms; it also runs the same on the null sound
device in real time. Not done: listening on a real speaker, and a Windows run.
