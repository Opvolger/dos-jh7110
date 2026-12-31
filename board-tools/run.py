"""Load the kernel and a disk image into RAM (TFTP, or serial YMODEM if that fails) and start it.
usage: run.py [--test | --test-disk | --test-video | --test-vesa | --test-sound | --install | --format-nvme] build/jh7110/kernel.img build/disk.img
BOARD=name chooses the board (boards.py). QEMU=path of qemu-system-riscv64: not a real board but a model
of it (tests/qemu/); "reset" ends the model and it starts again.
Only --format-nvme writes to the NVMe disk (Jupiter: the eMMC) from here: it ERASES the disk and makes one FAT32
partition "DOS" of 8 GB, drive C:. TFTP serves the project root (TFTP_SERVER overrides
the address). The board must be in DOS, at the U-Boot prompt, or booting (autoboot is interrupted).
--install: let DOS copy every directory of the image to C: and check the files with U-Boot (whose own
FAT driver gives a new directory a short name with ~1, the only name that DOS sees).
--test: run the self test and some shell commands, then apply the changed sectors to a copy of the
image (build/disk-after.img) and check that with fsck.fat and mtools. Ends at the U-Boot prompt.
--test-disk: write files to C:, reboot, check them in DOS and in U-Boot.
--test-video, --test-vesa: check the HDMI picture with the capture device.
--test-usb: keyboard, screen and hub, also plugging in and out (only with QEMU).
--test-net: get an address and a file from this computer (only with QEMU).
--test-sound: record the HDMI sound with the capture device and check the tones of SNDTEST.EXE."""
import datetime, os, re, socket, subprocess, sys, time, zlib
import serial

args = sys.argv[1:]
test = '--test' in args
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))	# python3 -I does not do this
from boards import board, name as board_name
kernel, disk = [a for a in args if a[:2] != '--']
PORT, PROMPT, QEMU = os.environ.get('SERIAL_PORT', '/dev/ttyUSB0'), board['prompt'], os.environ.get('QEMU')
if QEMU:
    sys.path.insert(0, 'tests/qemu')
    import atexit, machine
    atexit.register(machine.clean)
    s = None
else:
    if not PROMPT: sys.exit(f'{board_name}: only in QEMU')
    KADDR, DADDR = board['kernel'], board['disk']
    if os.path.getsize(disk) > 32 << 20: DADDR = board.get('big_disk', DADDR)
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
def to_prompt(t, unknown=False):
    """to U-Boot, after "reboot" in DOS or (unknown) from anywhere. Ctrl-C (or board['stop']) stops the automatic
    start, but not too early: it would stop REBOOT.COM too"""
    if QEMU:
        if s and not machine.stopped(s, 15): sys.exit('*** the board did not reset')
        return
    if unknown:
        s.write(b'\x03\r')
        end, b = time.time() + 1, b''
        while time.time() < end: b += s.read(4096)
        if b.endswith(PROMPT): return
        if re.search(rb'[A-Z]:\\[^\r\n]*>$', b): s.write(b'reboot\r')
        unknown = not b.endswith(b'>')		# else it is U-Boot, starting, or something that does not answer
    if not unknown: wait(b'U-Boot', t, quiet=True)
    wait(PROMPT, t, board.get('stop', b'\x03'), quiet=True)
    global rest
    s.write(b'\x03')		# an empty line again
    time.sleep(0.3); s.reset_input_buffer(); rest = b''
def cmd(c, until=PROMPT, t=10):
    s.write(c.encode() + b'\r'); return wait(until, t)
def type_line(text):
    for ch in text.encode() + b'\r':
        s.write(bytes([ch])); time.sleep(0.002)

def crc_is(data, before=''):
    """does the memory at DADDR have this? before: a command first, such as load; returns also its output"""
    sep = '; ' if before else ''
    if board['crc'] == 'quiet':		# this crc32 prints nothing, but it can put the result in memory
        out = cmd(f'{before}{sep}crc32 {DADDR:#x} {len(data):#x} {KADDR:#x}; md.b {KADDR:#x} 4', t=60)
        return zlib.crc32(data).to_bytes(4, 'big').hex(' ').encode() in out, out
    out = cmd(f'{before}{sep}crc32 {DADDR:#x} {len(data):#x}', t=60)
    return f'==> {zlib.crc32(data):08x}'.encode() in out, out

network = None
def load(img, addr):
    global network
    if network is None:
        if 'mac' in board: cmd('setenv ethaddr ' + board['mac'])
        bound = re.search(rb'bound to address ([0-9.]+)', cmd('setenv autoload no; dhcp', t=40))
        network = bool(bound)
        if bound:		# our own address, as the board sees it
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as u:
                u.connect((bound[1].decode(), 69))
                cmd('setenv serverip ' + os.environ.get('TFTP_SERVER', u.getsockname()[0]))
        cmd('setenv tftptimeout 1000; setenv tftptimeoutcountmax 2')
    first = board.get('tftp', addr)
    if network and b'Bytes transferred' in cmd(f'tftpboot {first:#x} {img}', t=120 + os.path.getsize(img) // 400000):
        if first != addr: cmd(f'cp.b {first:#x} {addr:#x} {os.path.getsize(img):#x}')
        return
    network = False
    print('\n*** TFTP failed (firewall? see README), loading over serial')
    cmd(f'loady {addr:#x}', b'C')
    os.set_blocking(s.fileno(), True)
    subprocess.run(['sb', '-q', '-k', img], stdin=s.fileno(), stdout=s.fileno(), check=True, timeout=900)
    os.set_blocking(s.fileno(), False)
    wait(PROMPT, 10)

def boot():
    global now, network
    network = None		# U-Boot has just started
    if QEMU:
        global s
        now = datetime.datetime.now()
        s = machine.start(QEMU, board_name, kernel, disk, f'dostime={now:%Y%m%d%H%M%S}' + (' dostest=1' if test else ''))
        wait(b'DOS for RISC-V', 25)
        return
    load(disk, DADDR)
    load(kernel, KADDR)
    if board['before']: cmd(board['before'])	# JH7110: the kernel uses the PCIe set-up of U-Boot
    now = datetime.datetime.now()
    cmd(f'setenv bootargs dostime={now:%Y%m%d%H%M%S}' + (' dostest=1' if test else '') + board.get('args', ''))
    size = (os.path.getsize(disk) + 4095) & ~4095	# else U-Boot of the K1 finds no place for the device tree
    cmd(f'booti {KADDR:#x} {DADDR:#x}:{size:x} ${{fdtcontroladdr}}', b'DOS for RISC-V', 25)

def format_drive():
    """make the partition table and an empty file system in a sparse file; write the used parts"""
    rw = board['drive'].split()[0]		# nvme or mmc
    if rw == 'nvme':
        out = cmd('pci enum; nvme scan; nvme info')
        sectors = int(re.search(rb'\((\d+) x 512\)', out)[1])
    else:					# U-Boot does not say how large it is: look for the last sector
        if b'is current device' not in cmd(board['scan']): sys.exit('*** no eMMC')
        cmd('mmc info; mmc part')
        sectors, step = 0, 1 << 30
        while step:
            if b'read: OK' in cmd(f'mmc read {DADDR:#x} {sectors + step - 1:#x} 1'): sectors += step
            step >>= 1
        if sectors < 9 << 21: sys.exit(f'*** only {sectors} sectors?')
    print(f'\n\nEVERYTHING on this disk of the board ({board["drive"]}, {sectors} sectors) will be erased.')
    if input('Type ERASE to go on: ') != 'ERASE': sys.exit('Nothing was changed.')
    img, start, size = 'build/nvme.img', 2048, 8 << 21
    if os.path.exists(img): os.remove(img)
    with open(img, 'wb') as f: f.truncate(sectors * 512)
    subprocess.run(['sfdisk', '-q', img], check=True, text=True, input='label: gpt\n'
        f'start={start}, size={size}, name=DOS, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7\n')
    subprocess.run(['mkfs.fat', '-F', '32', '-s', '32', '-n', 'DOS', f'--offset={start}', '-h', str(start),
                    img, str(size // 2)], check=True, stdout=subprocess.DEVNULL)
    with open(img, 'rb') as f:
        f.seek(start * 512); b = f.read(512)
        used = start + int.from_bytes(b[14:16], 'little') + b[16] * int.from_bytes(b[36:40], 'little') + b[13]
        for name, first, n in (('head', 0, used), ('tail', sectors - 33, 33)):
            f.seek(first * 512); data = f.read(n * 512)
            open(f'build/nvme-{name}.img', 'wb').write(data)
            load(f'build/nvme-{name}.img', DADDR)
            out = cmd(f'{rw} write {DADDR:#x} {first:#x} {n:#x}', t=60)
            if b'OK' not in out: sys.exit('*** writing failed')
            cmd(f'mw.b {DADDR:#x} 0 {n * 512:#x}; {rw} read {DADDR:#x} {first:#x} {n:#x}', t=60)
            if not crc_is(data)[0]:
                sys.exit('*** the disk has other data than was written')
    os.remove(img)
    cmd(f'{board["scan"]}; {rw} part; fatinfo {board["drive"]}; ls {board["drive"]}')

to_prompt(40, unknown=True)
if '--format-nvme' in args:
    if board_name not in ('jh7110', 'k1') or QEMU: sys.exit('Only for the NVMe disk of the VisionFive and the eMMC of the Jupiter')
    format_drive()
    sys.exit(0)
boot()
extra = {'--test-disk': 'test_disk', '--test-video': 'test_video', '--test-vesa': 'test_vesa',
          '--test-sound': 'test_sound', '--test-usb': 'test_usb', '--test-net': 'test_net', '--install': 'install'}
extra = [f for o, f in extra.items() if o in args]
if not test and not extra: sys.exit(0)

def check(ok, what):
    if not ok: bad.append(what)
def prompt(t):
    """wait for the prompt of the shell, at the end of the output; returns the output"""
    global rest
    end, b, rest = time.time() + t, rest, b''
    while True:
        d = s.read(4096)
        b += d
        if not d and re.search(rb'(^|\r\n|\x1b\[\d+A|\x1b\[2J\r?)[A-Z]:\\[A-Z0-9_.\\]*>$', b): break
        if b'KERNEL PANIC' in b: wait(b'Press a key to reboot', 5)
        if time.time() > end: sys.exit(f'\n*** TIMEOUT waiting for the DOS prompt')
        sys.stdout.write(d.decode(errors='replace')); sys.stdout.flush()
    global log
    log += b
    return b
def dos(line, *expect, t=15, keys=None):
    """a command; its output must have the expected texts. keys: (text to wait for, key) pairs"""
    global rest
    type_line(line)
    out = b''
    for text, key in keys or []:
        out += wait(text.encode(), t)
        s.write(key.encode())
    out += prompt(t)
    for e in expect: check(e.encode() in out, f'{line}: {e}')
    return out
def test_vesa():
    test_video(True)

def test_video(vesa=False):
    """compare what the HDMI capture device sees with what should be on the screen"""
    from PIL import Image
    def grab(name, seconds=1):
        time.sleep(0.3 if QEMU else seconds)
        png = f'build/screen-{board_name}-{name}.png'
        if QEMU:
            if board_name in ('sg2000', 'cv1800b'): check(machine.same_picture(png), f'every pixel of {name} is sent')
            else: machine.screen(png)
        else:
            subprocess.run(['board-tools/screenshot.sh', png], check=True, stdout=subprocess.DEVNULL)
        im = Image.open(png).convert('RGB')	# stretched, and one line lower; take the middle of each pixel
        w, h = im.size
        dy = 0.5 if QEMU else 1.5
        return lambda x, y: im.getpixel((int((x + 0.5) * w / 640), min(h - 1, int((y + dy) * h / 480))))
    def near(im, x, y, want, what):
        got = im(x, y)
        check(all(abs(a - b) < 50 for a, b in zip(got, want)), f'{what}: {got}, not {want}')
    f = open('kernel/font.c').read()
    font = [[int(v, 16) for v in re.findall('0x(..)', l)] for l in f.splitlines() if l.startswith('\t{')]
    def text_is(im, row, col, text):
        wrong = 0
        for i, c in enumerate(text.encode()):
            for y in range(16):
                for x in range(8):
                    on = im((col + i) * 8 + x, 40 + row * 16 + y)[1] > 85
                    wrong += on != bool(font[c][y] >> (7 - x) & 1)
        check(wrong < len(text) * 128 * 0.05, f'text on the screen: {text} ({wrong} pixels)')
    prompt(30)
    if vesa:
        out = dos('vidtest v').decode('latin1')
        modes = re.findall(r'(1\w\w)h +(\d+) x +(\d+) +(\d+) bits', out)
        check(len(modes) == board.get('modes', 12), 'list of VESA modes')
        for nr, w, h, bits in modes:
            type_line('vidtest v ' + nr)
            out = wait(b'blank: ', 20) + wait(b'us each', 5)
            us = int(re.findall(rb'(\d+) us each', out)[-1])
            check(16000 < us < (60000 if QEMU else 17400), f'mode {nr}: {us} us per picture')
            im = grab(nr, 2)			# the capture device needs a moment for a new signal
            top = 40 if h == '400' else 0		# in the middle of 640x480
            high = 480 - 2 * top
            for y in range(8):
                for x in range(8):
                    near(im, x * 80 + 40, top + (y + 0.5) * high / 8, (x * 36, y * 36, 128), f'mode {nr}, block {x},{y}')
            for x, y in ((3, 240), (636, 240), (320, top + 3), (320, 479 - top - 3)):
                near(im, x, y, (255, 255, 255), f'mode {nr}, border {x},{y}')
            s.write(b' '); prompt(5)
        dos('dir /b *.txt')
        im = grab('again', 2)
        text_is(im, 1, 0, 'README.TXT')
    else:
        dos('cls')
        dos('dir /b *.txt')
        im = grab('dir')
        text_is(im, 0, 0, 'A:\\>dir /b *.txt')
        text_is(im, 1, 0, 'README.TXT')
        type_line('vidtest t'); wait(b'normal', 10, quiet=True)
        im = grab('text')
        text_is(im, 24, 20, 'normal')
        near(im, 3 * 3 * 8 + 8, 40 + 11 * 16 + 1, (0, 170, 0), 'green background')
        s.write(b' '); prompt(5)
        type_line('vidtest g')
        out = wait(b'blank: ', 20) + wait(b'us each', 5)
        us = [int(v) for v in re.findall(rb'(\d+) us each', out)]
        check(us[0] < 10000 and 16000 < us[1] < 17400, f'speed {us}')
        im = grab('graphics')
        for x, y, c in ((60, 60, (0, 0, 170)), (340, 60, (85, 85, 85)), (300, 430, (255, 129, 0)), (0, 200, (255, 255, 255)),
                        (639, 200, (255, 255, 255)), (300, 20, (0, 0, 0))):
            near(im, x, y, c, f'mode 13h at {x},{y}')
        s.write(b' '); prompt(5)
    type_line('reboot')
    to_prompt(60)

def test_sound():
    import wave
    import numpy as np
    subprocess.run(['amixer', '-q', '-c', 'Capture', 'sset', 'Digital In', 'cap'], check=True)
    prompt(30)
    wav = 'build/sound.wav'
    rec = subprocess.Popen(['timeout', '20', 'ffmpeg', '-hide_banner', '-loglevel', 'error', '-f', 'alsa', '-ac', '2',
                            '-sample_rate', '48000', '-i', 'hw:CARD=Capture,DEV=0', '-t', '6', '-y', wav])
    time.sleep(1.5)
    out = dos('sndtest', 'beep')
    ms = re.search(rb'2000 ms in (\d+) ms', out)
    check(ms and 1980 <= int(ms[1]) <= 2100, 'speed')
    check(rec.wait() == 0, 'recording')
    w = wave.open(wav)
    n = w.getframerate() // 10			# pieces of 0.1 s, so steps of 10 Hz
    a = np.frombuffer(w.readframes(w.getnframes()), np.int16).reshape(-1, 2).astype(float)
    def tone(x):
        return int(np.abs(np.fft.rfft(x * np.hanning(n)))[1:].argmax() + 1) * 10 if np.sqrt((x ** 2).mean()) > 100 else 0
    heard = [(tone(a[i:i + n, 0]), tone(a[i:i + n, 1])) for i in range(0, len(a) - n + 1, n)]
    print('\n', heard)
    check(19 <= heard.count((1000, 1500)) <= 21, '2 s of 1000 Hz left and 1500 Hz right')
    check(1 <= heard.count((800, 800)) <= 3, 'beep of 800 Hz')
    type_line('reboot')
    to_prompt(60)

def test_usb():
    """only with the model: keys and the mouse, and pulling out and plugging in while DOS runs"""
    from PIL import Image
    if not QEMU: sys.exit('--test-usb needs QEMU')
    screen = board_name in ('sg2000', 'cv1800b')
    devices = [u for u in machine.USB if screen or 'display' not in u]
    def keys(*names):		# QEMU keeps 16 key events and loses the rest, also when a key goes up
        for n in names:
            machine.monitor('sendkey ' + n)
            time.sleep(0.12)
    def picture(name):
        check(machine.same_picture(f'build/screen-{board_name}-{name}.png'), f'every pixel of {name} is sent')
        return Image.open(f'build/screen-{board_name}-{name}.png').convert('RGB').tobytes()
    prompt(30)
    dos('cls')
    keys(*'echo', 'spc', *'usb', 'shift-1', 'ret')
    check(b'\r\nusb!\r\n' in prompt(5), 'USB keyboard')
    machine.monitor('device_del keyboard')
    time.sleep(1)
    machine.monitor(f'device_add {machine.USB[2]}')
    time.sleep(1.5)
    keys(*'echo', 'spc', *'again', 'ret')
    check(b'\r\nagain\r\n' in prompt(5), 'USB keyboard, plugged in again')
    type_line('moustest')
    wait(b'ends this', 5)
    time.sleep(0.3)
    machine.monitor('mouse_move 30 -20 0', 'mouse_button 1', 'mouse_button 0', 'mouse_move 0 0 1', 'mouse_move 0 0 1', 'mouse_move 0 0 -1')
    time.sleep(0.5)
    s.write(b' ')
    out = prompt(5)
    check(re.search(rb'x 30 y -20 ', out) and b'left' in out, 'USB mouse')
    check(re.search(rb'wheel -?1 ', out), 'the wheel of the mouse')
    if screen:
        machine.monitor('device_del screen')
        dos('dir /b *.txt', 'README.TXT')		# DOS goes on without a screen
        machine.monitor(f'device_add {machine.USB[1]}')
        time.sleep(2)
    keys(*'echo', 'spc', *'new', 'ret')
    prompt(5)
    if screen: old = picture('usb1')
    machine.monitor('device_del hub')			# everything at once
    time.sleep(0.5)
    machine.monitor(*('device_add ' + u for u in devices))
    time.sleep(4)
    if screen:			# the cursor blinks
        check(any(picture('usb2') == old or time.sleep(0.07) for _ in range(20)), 'the same picture after pulling out the hub')
        check(len(set(old)) > 1, 'the picture is not empty')
    keys(*'echo', 'spc', *'hub', 'ret')
    check(b'\r\nhub\r\n' in prompt(5), 'USB keyboard after pulling out the hub')
    type_line('reboot')
    to_prompt(60)

def test_net():
    """only with the model: its network is 10.0.2.x, and 10.0.2.2 is this computer"""
    import functools, http.server, tempfile, threading
    if not QEMU: sys.exit('--test-net needs QEMU')
    class Quiet(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *a): pass
    data = os.urandom(3000001)
    with tempfile.TemporaryDirectory() as d:
        open(d + '/net.bin', 'wb').write(data)
        server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=d))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        prompt(30)
        dos('dhcp', '1000 Mbit/s' if board_name == 'k1' else '100 Mbit/s', '10.0.2.15', t=30)
        dos('ping 10.0.2.2', '4 sent, 4 received', t=30)
        dos('ping -l 1472 -n 2 10.0.2.2', '2 sent, 2 received', t=30)
        dos(f'htget http://10.0.2.2:{server.server_port}/net.bin c:\\net.bin', '3000001 bytes', t=60)
        machine.monitor('set_link net0 off')
        time.sleep(1.5)
        dos('dhcp', 'cable is not connected', t=30)
        machine.monitor('set_link net0 on')
        time.sleep(1.5)
        dos('ping 10.0.2.2', '4 sent, 4 received', t=30)
        server.shutdown()
    type_line('reboot')
    to_prompt(60)
    got = subprocess.run(['mcopy', '-n', '-i', f'{machine.D}card.img@@{machine.START * 512}', '::NET.BIN', '-'], capture_output=True).stdout
    check(got == data, 'the file from the network')

def install():
    out = subprocess.run(['mdir', '-/', '-b', '-i', disk, '::'], capture_output=True, text=True, check=True).stdout
    files = [f[3:] for f in out.split() if f.count('/') > 1 and f[-1] != '/']	# DIR/NAME or DIR/DIR/NAME
    dirs = [f[3:-1] for f in out.split() if f.count('/') > 1 and f[-1] == '/']
    prompt(30)
    for d in sorted(dirs):
        copy, d = any(os.path.dirname(f) == d for f in files), d.replace('/', '\\')
        dos(f'if not exist c:\\{d}\\nul md c:\\{d}')
        if copy: dos(f'copy /y a:\\{d}\\*.* c:\\{d}', '=>', t=60 + os.path.getsize(disk) // 1000000)
        dos(f'dir c:\\{d}')
    type_line('reboot')
    to_prompt(60)
    if not board['crc']:
        print('\nThis U-Boot has no crc32: the files are not checked')
        return
    cmd(board['scan'])
    for f in files:
        data = subprocess.run(['mtype', '-i', disk, f'::{f}'], capture_output=True, check=True).stdout
        ok, out = crc_is(data, f'load {board["drive"]} {DADDR:#x} /{f}')
        check(ok and f'{len(data)} bytes read'.encode() in out, f)

def test_disk():
    want = open('build/programs/COMMAND.COM', 'rb').read()
    prompt(30)
    dos('c:')
    dos('if exist t\\kept.txt del t\\kept.txt')	# from the last time
    dos('md t')
    dos('copy /y a:*.* t', 'COMMAND.COM', t=30)
    dos('cd t')
    size = ' 8' if QEMU else ''	# the model is slow
    dos('nvmetest w' + size, '\r\n0 failures', t=60)
    dos('ren readme.txt kept.txt')
    dos('del crash.exe')
    dos('dir', 'KEPT', 'bytes free')
    type_line('reboot')
    to_prompt(60)
    boot()
    prompt(30)
    dos('dir c:\\t', 'KEPT')
    dos('type c:\\t\\kept.txt', 'Welcome to DOS on RISC-V')
    dos('if exist c:\\t\\crash.exe echo STILL THERE')
    check(b'\r\nSTILL THERE' not in log, 'crash.exe deleted')
    dos('c:')
    dos('cd \\t')
    dos('nvmetest r' + size, '\r\n0 failures', t=60)
    dos('libtest', '\r\n0 failures', t=30)	# a program from C:
    type_line('reboot')
    to_prompt(60)
    if QEMU:				# is it also right for another FAT driver?
        check(machine.card_file('t/COMMAND.COM') == want, 'COMMAND.COM read by mtools')
        check(machine.card_check(), 'fsck.fat')
        return
    if not board['crc']: return
    cmd(board['scan'])
    check(crc_is(want, f'load {board["drive"]} {DADDR:#x} /t/COMMAND.COM')[0], 'COMMAND.COM read by U-Boot')

if extra:
    globals()[extra[0]]()
    print('FAILED: ' + '; '.join(bad) if bad else 'ALL CHECKS PASSED, board is back in U-Boot')
    sys.exit(bool(bad))
out = prompt(30)
check(b'FreeCom version' in out and b'Welcome to DOS on RISC-V' in out, 'start, AUTOEXEC.BAT')
out = dos('test', '\r\n0 failures', t=60)
check(b'FAIL' not in out, 'TEST.EXE')
out = dos('libtest', '\r\n0 failures', t=30)
check(b'FAIL' not in out, 'LIBTEST.EXE')
dos('crash', 'illegal instruction')
dos('echo %errorlevel%', '\r\n255\r\n')
# Ctrl-C: with a handler that goes on the first time, and without one
out = dos('ctrlc', 'handler called', 'got a after 1 Ctrl-C', keys=[
    ('then a\r\n', '\x03'), ('handler called\r\n', 'a'), ('after 1 Ctrl-C\r\n', '\x03')])
check(b'FAIL' not in out, 'Ctrl-C ends the program')
dos('ctrlc x', keys=[('press Ctrl-C\r\n', '\x03')])
dos('echo %errorlevel%', '\r\n95\r\n')
dos('ver /r', 'FreeCom version', 'DOS version 7.10', 'FreeDOS kernel')
dos('dir', 'README', 'TEST1', f'{now:%m-%d-%y}', 'bytes free', 'Serial Number')
if os.path.exists('build/programs/SYSFETCH.EXE'): dos('sysfetch', 'Board ', 'CPU ', 'FreeDOS', 'free for DOS')
dos('type READ\t', 'Welcome to DOS on RISC-V')		# Tab completes the name
dos('md docs')
dos('copy test1.dat docs\\copy.dat')
dos('cd docs')
dos('dir', 'COPY     DAT        50,000')
dos('copy \\readme.txt a.txt')
dos('ren a.txt b.txt')
dos('dir /b', 'B.TXT')
dos('del nofile.txt', 'not found')
dos('cd \\')
dos('del moved.txt')
# redirection, a pipe, a batch file with parameters, FOR, IF and GOTO
dos('echo one>list.txt')
dos('echo two>>list.txt')
dos('type list.txt', '\r\none\r\ntwo\r\n')
dos('type list.txt | testpipe', 'read from the pipe: one')
for line in ('@echo off', 'set v=%1', 'if "%2"=="" goto end', 'for %%f in (r*.txt *.bat) do echo [%%f]',
             'shift', 'echo %v% %1', ':end', 'echo done'):
    dos(f'echo {line.replace("%", "%%")}>>batch.bat')
out = dos('batch x y', '[README.TXT]', '[AUTOEXEC.BAT]', '\r\nx y\r\n', '\r\ndone')
check(b'[README.TXT]' not in dos('batch x', 'done'), 'IF and GOTO')
# edit a line with the arrow keys, and get it back from the history
dos('echo acd\x1b[D\x1b[Db', '\r\nabcd\r\n')
dos('\x1b[A', '\r\nabcd\r\n')
dos('cls')
type_line('reboot')
out = wait(b'SEC END', 120, quiet=True)
wait(b'\n', 5)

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
after = os.path.splitext(disk)[0] + (f'-{board_name}' if QEMU else '') + '-after.img'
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
check(mtype('LIST.TXT') == b'one\r\ntwo\r\n', 'LIST.TXT contents')
check(mtype('MOVED.TXT') == b'', 'MOVED.TXT deleted')

to_prompt(60)
print('FAILED: ' + '; '.join(bad) if bad else 'ALL CHECKS PASSED, board is back in U-Boot')
sys.exit(bool(bad))
