"""The first frames of a recorded input, then Escape and "restart level" or "quit" with its question answered by yes; or
"fall": the up key held for 20 s, so that the ball rolls off and comes back; or "pause": Escape, back to the game by the
menu's first entry, and the up key held for 10 s.
    python menu_input.py IN.raw OUT.raw restart|quit|fall|pause [--frames 1500]
A recorded TAS never leaves its level and hardly ever loses a ball, so only such an input shows what happens when the
scripts are switched off, or when a new ball is brought.
A .raw is one float (frame length, ms) and one word of keys per frame (bts_input_frame)."""
import argparse, struct
from pathlib import Path

UP, DOWN, LEFT, ESCAPE, ENTER = 1, 2, 4, 128, 256
a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
a.add_argument('input', type=Path); a.add_argument('output', type=Path); a.add_argument('what', choices=('restart', 'quit', 'fall', 'pause'))
a.add_argument('--frames', type=int, default=1500)
a = a.parse_args()
out = list(struct.iter_unpack('<fI', a.input.read_bytes()))[:a.frames]
ms = out[0][0]
if a.what == 'fall': out += [(ms, UP)] * int(20000 / ms)
elif a.what == 'pause':
    for key, wait in ((ESCAPE, 2000), (ENTER, 1000)):
        out += [(ms, key)] * int(80 / ms) + [(ms, 0)] * int(wait / ms)
    out += [(ms, UP)] * int(10000 / ms)
else:
    entry = DOWN if a.what == 'restart' else UP
    for key, wait in ((ESCAPE, 1400), (entry, 400), (ENTER, 1400), (LEFT, 400), (ENTER, 3400)):
        out += [(ms, key)] * int(80 / ms) + [(ms, 0)] * int(wait / ms)
a.output.write_bytes(b''.join(struct.pack('<fI', *frame) for frame in out))
