"""Load a kernel image into RAM over TFTP (or serial YMODEM if that fails) and start it.
Nothing is written to disk. TFTP serves the project root; TFTP_SERVER overrides the address.
usage: run.py [--test] build/kernel.img
The board must be at the U-Boot prompt, or in autoboot (it is interrupted).
--test: answer the self test and check the output; ends back at the U-Boot prompt."""
import os, subprocess, sys, time
import serial
args = sys.argv[1:]
test = '--test' in args
img = [a for a in args if a != '--test'][0]
PORT, PROMPT = '/dev/ttyUSB0', b'StarFive # '
s = serial.Serial(PORT, 115200, timeout=0.05)
log = b''
def wait(text, t, spam=None):
    global log
    end, b = time.time() + t, b''
    while time.time() < end:
        if spam: s.write(spam)
        d = s.read(4096); b += d; log += d
        sys.stdout.write(d.decode(errors='replace')); sys.stdout.flush()
        if text in b: return b
    sys.exit(f'\n*** TIMEOUT waiting for {text!r}')
def to_prompt(t):
    wait(PROMPT, t, b'\x03')
    time.sleep(0.3); s.reset_input_buffer()
def cmd(c, until=PROMPT, t=10):
    s.write(c.encode() + b'\r'); return wait(until, t)
to_prompt(40)
def tftp():
    if b'bound to address' not in cmd('setenv autoload no; dhcp', t=40): return False
    cmd('setenv serverip ' + os.environ.get('TFTP_SERVER', '192.168.2.34'))
    cmd('setenv tftptimeout 1000; setenv tftptimeoutcountmax 2')
    return b'Bytes transferred' in cmd('tftpboot 0x40200000 ' + img, t=60)
def ymodem():
    cmd('loady 0x40200000', b'C')
    os.set_blocking(s.fileno(), True)
    subprocess.run(['sb', '-q', '-k', img], stdin=s.fileno(), stdout=s.fileno(), check=True, timeout=120)
    os.set_blocking(s.fileno(), False)
    wait(PROMPT, 10)
if not tftp():
    print('\n*** TFTP failed (firewall? see README), loading over serial')
    ymodem()
cmd('booti 0x40200000 - ${fdtcontroladdr}', b'DOS for RISC-V', 15)
if not test: sys.exit(0)
wait(b'your name? ', 10)
for ch in b'Basx\x08\r': s.write(bytes([ch])); time.sleep(0.02)
out = wait(b'Press a key to reboot', 10)
bad = [x for x in (b'18 ticks in 1 second', b'40h ok', b'bad handle ok', b'Hello, Bas!',
    b'exit code 42 ', b'illegal instruction', b'exit code 255 ') if x not in log]
s.write(b' '); to_prompt(60)
print('\n' + ('FAILED, missing: %r' % bad if bad else 'ALL CHECKS PASSED, board is back in U-Boot'))
sys.exit(bool(bad))
