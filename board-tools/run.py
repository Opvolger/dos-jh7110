"""Load the kernel and a disk image into RAM (TFTP, or serial YMODEM if that fails) and start it.
usage: run.py [--test] build/kernel.img build/disk.img
Nothing is written to a disk of the board. TFTP serves the project root (TFTP_SERVER overrides
the address). The board must be at the U-Boot prompt or booting (autoboot is interrupted).
--test: run the self test and some shell commands, then apply the changed sectors to a copy of the
image (build/disk-after.img) and check that with fsck.fat and mtools. Ends at the U-Boot prompt."""
import datetime, os, re, subprocess, sys, time
import serial

args = sys.argv[1:]
test = '--test' in args
kernel, disk = [a for a in args if a != '--test']
PORT, PROMPT = '/dev/ttyUSB0', b'StarFive # '
KADDR, DADDR = 0x40200000, 0x48000000
s = serial.Serial(PORT, 115200, timeout=0.02)
log = b''
bad = []

rest = b''		# received after the text of the last wait()
def wait(text, t, spam=None, quiet=False):
    global log, rest
    end, b, rest = time.time() + t, rest, b''
    while True:
        if text in b:
            i = b.index(text) + len(text)
            rest = b[i:]
            return b[:i]
        if b'Press a key to reboot' in b and (b'KERNEL PANIC' in b or b'PANIC:' in b):
            s.write(b' ')
            sys.exit('\n*** the kernel crashed, rebooting the board')
        if time.time() > end:
            if quiet: print('last output:', log[-500:].decode(errors='replace'))
            sys.exit(f'\n*** TIMEOUT waiting for {text!r}')
        if spam: s.write(spam)
        d = s.read(4096); b += d; log += d
        if not quiet:
            sys.stdout.write(d.decode(errors='replace')); sys.stdout.flush()
def to_prompt(t):
    wait(PROMPT, t, b'\x03', quiet=True)
    global rest
    time.sleep(0.3); s.reset_input_buffer(); rest = b''
def cmd(c, until=PROMPT, t=10):
    s.write(c.encode() + b'\r'); return wait(until, t)
def type_line(text):
    for ch in text.encode() + b'\r':
        s.write(bytes([ch])); time.sleep(0.002)

network = None
def load(img, addr):
    global network
    if network is None:
        network = b'bound to address' in cmd('setenv autoload no; dhcp', t=40)
        cmd('setenv serverip ' + os.environ.get('TFTP_SERVER', '192.168.2.34'))
        cmd('setenv tftptimeout 1000; setenv tftptimeoutcountmax 2')
    if network and b'Bytes transferred' in cmd(f'tftpboot {addr:#x} {img}', t=120):
        return
    network = False
    print('\n*** TFTP failed (firewall? see README), loading over serial')
    cmd(f'loady {addr:#x}', b'C')
    os.set_blocking(s.fileno(), True)
    subprocess.run(['sb', '-q', '-k', img], stdin=s.fileno(), stdout=s.fileno(), check=True, timeout=900)
    os.set_blocking(s.fileno(), False)
    wait(PROMPT, 10)

to_prompt(40)
load(disk, DADDR)
load(kernel, KADDR)
now = datetime.datetime.now()
cmd(f'setenv bootargs dostime={now:%Y%m%d%H%M%S}' + (' dostest=1' if test else ''))
cmd(f'booti {KADDR:#x} {DADDR:#x}:{os.path.getsize(disk):x} ${{fdtcontroladdr}}', b'DOS for RISC-V', 25)
if not test: sys.exit(0)

def check(ok, what):
    if not ok: bad.append(what)
out = wait(b':\\>', 60)
check(b'\r\n0 failures' in out and b'FAIL' not in out, 'self test')
check(b'Self test ended, exit code 0' in out, 'self test exit code')
check(b'illegal instruction' in out and b'Crash test ended, exit code 255' in out, 'crash test')

def dos(line, *expect):
    type_line(line)
    wait(b'\r\n', 5)
    out = wait(b'A:\\', 10)	# the prompt is A:\DIR>, but '>' alone is also in <DIR>
    wait(b'>', 5)
    for e in expect: check(e.encode() in out, f'{line}: {e}')
dos('ver', 'DOS version 7.10')
dos('time', f'{now:%Y-%m-%d}')
dos('dir', 'README.TXT', 'TEST1.DAT', f'{now:%Y-%m-%d}', 'bytes free')
dos('type readme.txt', 'Welcome to DOS on RISC-V')
dos('md docs')
dos('copy test1.dat docs\\copy.dat')
dos('cd docs')
dos('dir', 'COPY.DAT', '50000')
dos('copy \\readme.txt a.txt')
dos('ren a.txt b.txt')
dos('dir b.txt', 'B.TXT')
dos('del nofile.txt', 'File not found')
dos('cd \\')
dos('del moved.txt')
type_line('exit')
out = wait(b'SEC END', 120, quiet=True)
wait(b'Press a key to reboot', 10)

# rebuild the image from the changed sectors
image = bytearray(open(disk, 'rb').read())
n = 0
for m in re.finditer(rb'SEC (\d+) ([0-9a-f]{1024}) (\d+)\r', out):
    data = bytes.fromhex(m[2].decode())
    if sum(data) != int(m[3]): sys.exit('*** serial error in a sector, run again')
    image[int(m[1]) * 512:int(m[1]) * 512 + 512] = data
    n += 1
total = int(re.search(rb'SEC END (\d+)', log)[1])
check(n == total, f'{n} of {total} sectors received')
after = os.path.splitext(disk)[0] + '-after.img'
open(after, 'wb').write(image)
print(f'\n{n} changed sectors')
r = subprocess.run(['fsck.fat', '-n', after], capture_output=True, text=True)
print(r.stdout + r.stderr); check(r.returncode == 0, 'fsck.fat')
def mtype(name):
    return subprocess.run(['mcopy', '-n', '-i', after, '::' + name, '-'], capture_output=True).stdout
want = bytes((i * 7 + (i >> 8) * 13 + (i >> 16)) & 255 for i in range(50000))
check(mtype('TEST1.DAT') == want, 'TEST1.DAT contents')
check(mtype('DOCS/COPY.DAT') == want, 'COPY.DAT contents')
check(mtype('DOCS/B.TXT') == open('disk/README.TXT', 'rb').read(), 'B.TXT contents')
check(mtype('CRASH.TXT') == b'data', 'CRASH.TXT contents')
check(mtype('SUB/F03.TXT') == b'F03.TXT', 'F03.TXT contents')
check(mtype('MOVED.TXT') == b'', 'MOVED.TXT deleted')

s.write(b' '); to_prompt(60)
print('FAILED: ' + '; '.join(bad) if bad else 'ALL CHECKS PASSED, board is back in U-Boot')
sys.exit(bool(bad))
