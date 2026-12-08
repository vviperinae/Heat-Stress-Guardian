#!/usr/bin/env python3
"""Rebuilds lpc/voice_data.h from the phrases below.
Needs espeak-ng and ffmpeg on the PATH.  Usage: python3 tools/make_voice.py lpc/voice_data.h
Output is 8 kHz, 8-bit unsigned audio, played by voiceTick() in main.cpp (125 us per sample).
Keep phrases short: every second of speech costs 8 KB of flash."""
import os, subprocess, sys, tempfile

PHRASES = [
    ("FALL", "Fall detected. Press up if you are okay."),
    ("DANGER", "Danger. Stop work and cool down."),
    ("WARNING", "Warning. Heat stress rising. Drink water."),
    ("CHECKIN", "No movement. Please check in."),
]
FILTER = ("highpass=f=250,lowpass=f=3500,silenceremove=start_periods=1:start_threshold=-50dB,areverse,"
          "silenceremove=start_periods=1:start_threshold=-50dB,areverse,loudnorm=I=-12:TP=-1,alimiter=limit=0.95")

out = sys.argv[1] if len(sys.argv) > 1 else "voice_data.h"
tmp = tempfile.mkdtemp()
clips = []
for name, text in PHRASES:
    wav = os.path.join(tmp, name + ".wav")
    raw = os.path.join(tmp, name + ".raw")
    subprocess.run(["espeak-ng", "-v", "en-us+f3", "-s", "135", "-p", "55", "-g", "4", "-w", wav, text], check=True)
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", wav, "-ac", "1", "-ar", "8000", "-af", FILTER, "-f", "u8", raw], check=True)
    clips.append((name, text, open(raw, "rb").read()))

with open(out, "w") as f:
    f.write("// generated voice prompts: 8 kHz, 8-bit unsigned, played by voiceTick() in main.cpp\n")
    f.write("// made with espeak-ng; to change a phrase, edit tools/make_voice.py and run it again\n")
    f.write("#ifndef VOICE_DATA_H\n#define VOICE_DATA_H\n\n#include <stdint.h>\n\n")
    f.write("#define VOICE_COUNT %d\n\nenum\n{\n" % len(clips))
    for i, (n, _, _) in enumerate(clips):
        f.write("    VOICE_%s = %d,\n" % (n, i))
    f.write("};\n\n")
    for n, t, b in clips:
        f.write('// %s: "%s" (%d samples, %.1f s)\n' % (n, t, len(b), len(b) / 8000))
        f.write("static const uint8_t voice_%s[%d] =\n{" % (n.lower(), len(b)))
        for i, x in enumerate(b):
            if i % 16 == 0:
                f.write("\n   ")
            f.write(" %d," % x)
        f.write("\n};\n\n")
    f.write("static const uint8_t * const voice_table[VOICE_COUNT] =\n{\n")
    for n, _, _ in clips:
        f.write("    voice_%s,\n" % n.lower())
    f.write("};\n\nstatic const int voice_length[VOICE_COUNT] =\n{\n")
    for _, _, b in clips:
        f.write("    %d,\n" % len(b))
    f.write("};\n\n#endif\n")
print("wrote", out, sum(len(b) for _, _, b in clips), "bytes of audio")
