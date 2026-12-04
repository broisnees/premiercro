# Test data

- `apollo11-crew.jpg`: NASA photo S69-31739, the Apollo 11 crew (1969), a 500-pixel
  copy from Wikimedia Commons ("File:Apollo 11 Crew.jpg"). A work of NASA, in the
  public domain in the United States. Three frontal faces for the face finder tests.
- `whisper-cpp-ojf.json`: whisper.cpp's `whisper-cli -ojf` output format (full
  JSON with token offsets and probabilities) for a short made-up speech: a
  repeated take, a filler, an unsure word ("Kubernetes") and a speaker turn.
  Written by hand to the format, so the transcription tests run without
  whisper installed.
- `imageseq/frame_0001.png`, `frame_0002.png`, `frame_0004.png`: a numbered run
  of 32x24 solid stills (red, green, blue) with number 3 missing, made with
  FFmpeg's `color` source, for the image sequence import script.
- `layered.psd`: a 64x36 RGB Photoshop document with three layers (a navy
  Background, a white "Title" box stored RLE, a red "Badge" at 200 opacity),
  written byte by byte to the PSD format for the Import Layered File script.
