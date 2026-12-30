"""Send commands to the U-Boot prompt; wait for the prompt after each one.
usage: uboot.py [-t secs] [--until TEXT] 'cmd1' 'cmd2' ...
-t: max wait per command (default 10). --until: for the LAST command wait for TEXT
instead of the prompt (e.g. after `go`). Exit code 1 on a timeout."""
import argparse, os, re, sys, time
import serial
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))	# python3 -I does not do this
from boards import board
p = argparse.ArgumentParser()
p.add_argument('-t', type=float, default=10)
p.add_argument('--until')
p.add_argument('cmds', nargs='+')
a = p.parse_args()
s = serial.Serial(os.environ.get('SERIAL_PORT', '/dev/ttyUSB0'), 115200, timeout=0.05)
PROMPT = board['prompt']
def wait(text, t):
    end, b = time.time() + t, b''
    while time.time() < end:
        b += s.read(4096)
        if text in b:
            return b, True
    return b, False
s.write(b'\x03'); wait(PROMPT, 1); s.reset_input_buffer()
ok = True
for i, c in enumerate(a.cmds):
    s.write(c.encode() + b'\r')
    b, ok = wait(a.until.encode() if a.until and i == len(a.cmds) - 1 else PROMPT, a.t)
    print(re.sub(r'\x1b\[[0-9;?]*[A-Za-z]', '', b.decode(errors='replace')).replace('\r', ''), flush=True)
    if not ok:
        print(f'*** TIMEOUT after {a.t}s: {c}', file=sys.stderr); break
sys.exit(not ok)
