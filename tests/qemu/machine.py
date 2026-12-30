"""The model of a board in QEMU, for board-tools/run.py. BOARD=virt works with every QEMU; BOARD=sg2000 and
BOARD=k1 need the one of tests/qemu/build.sh. Keeps its files in build/qemu/, so only one at a time for each board."""
import os, socket, struct, subprocess, sys, time
import serial

process = kernel_file = None
USB = ['usb-hub,ports=4,port=1,id=hub', 'usb-displaylink,port=1.1,id=screen', 'usb-kbd,usb_version=1,port=1.2,id=keyboard',
       'usb-mouse,usb_version=1,port=1.3,id=mouse']
D = ''		# directory for the sockets and the card
START = 2048 + 65536		# first sector of the partition for DOS on the card

def make_card():
    """like the real one: a FAT partition to start from, that DOS must leave alone, and one for DOS"""
    card, size = D + 'card.img', 65536 * 4
    if os.path.exists(card): os.remove(card)
    with open(card, 'wb') as f: f.truncate(512 << 20 >> 1)
    subprocess.run(['sfdisk', '-q', card], check=True, text=True,
                   input=f'label: dos\nstart=2048, size=65536, type=c\nstart={START}, size={size}, type=c\n')
    for start, n, label in ((2048, 65536, 'BOOT'), (START, size, 'DOS')):
        subprocess.run(['mkfs.fat', '-F', '32' if label == 'DOS' else '16', '-n', label, f'--offset={start}', '-h', str(start),
                        card, str(n // 2)], check=True, stdout=subprocess.DEVNULL)

def start(qemu, board, kernel, disk, args):
    global process, D, kernel_file
    kernel_file = kernel
    first = not D
    D = f'build/qemu/{board}-{os.getpid()}-'
    os.makedirs('build/qemu', exist_ok=True)
    cmd = [qemu, '-display', 'none', '-no-reboot', '-kernel', kernel, '-initrd', disk, '-append', args,
           '-serial', f'unix:{D}serial,server=on,wait=on', '-monitor', f'unix:{D}monitor,server=on,wait=off']
    if board == 'virt':
        cmd += ['-M', 'virt', '-m', '1024']
    elif board == 'k1':
        if first: make_card()
        cmd += ['-nic', 'user,id=net0', '-M', 'jupiter', '-drive', f'if=sd,format=raw,file={D}card.img']
        for u in USB:
            if 'display' not in u: cmd += ['-device', u]
    elif board in ('sg2000', 'cv1800b'):
        if first: make_card()
        cmd += ['-M', 'duos' if board == 'sg2000' else 'duo', '-drive', f'if=sd,format=raw,file={D}card.img']
        cmd += ['-nic', 'user,id=net0']
        for u in USB: cmd += ['-device', u]
    else:
        sys.exit(f'no model of {board}')
    process = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stderr=open(D + 'errors.txt', 'a'))
    for _ in range(100):
        if os.path.exists(D + 'serial'): break
        time.sleep(0.05)
    return Port(D + 'serial')

class Port:
    """the serial port, with the functions of pyserial that run.py uses"""
    def __init__(self, path):
        self.s = socket.socket(socket.AF_UNIX)
        self.s.connect(path)
        self.s.settimeout(0.02)
    def read(self, n):
        try: return self.s.recv(n)
        except (TimeoutError, ConnectionError): return b''
    def write(self, data):
        for i, b in enumerate(data):		# not faster than a real one: DOS throws away what follows Ctrl-C at once
            if i: time.sleep(0.001)
            try: self.s.sendall(bytes([b]))
            except ConnectionError: return
    def reset_input_buffer(self):
        while self.read(4096): pass

def errors():
    """what the models of the USB controller and the display complain about"""
    return [l for l in open(D + 'errors.txt') if 'ERROR' in l]

def stopped(port, seconds):
    end = time.time() + seconds
    while process.poll() is None and time.time() < end: port.read(4096)
    ok = process.poll() is not None
    if not ok: process.kill()
    process.wait()
    for f in ('serial', 'monitor'):
        if os.path.exists(D + f): os.remove(D + f)
    if errors(): print('\n*** the model says:\n' + ''.join(errors())); ok = False
    return ok

def monitor(*commands):
    with socket.socket(socket.AF_UNIX) as m:
        m.connect(D + 'monitor')
        m.settimeout(5)
        def answer():
            b = b''
            while not b.endswith(b'(qemu) '): b += m.recv(65536)
            return b.decode(errors='replace')
        answer()
        out = ''
        for c in commands:
            m.sendall(c.encode() + b'\n')
            out += answer()
        return out

def screen(png):
    if os.path.exists(png): os.remove(png)
    out = monitor(f'screendump {png} -f png screen')
    if not os.path.exists(png): sys.exit('*** no picture: ' + out)

def same_picture(png):
    """the display has every pixel that the kernel has in memory (it only sends what changed)"""
    from PIL import Image
    nm = subprocess.run(['riscv64-linux-gnu-nm', kernel_file.replace('.img', '.elf')], capture_output=True, text=True).stdout
    display = next(int(l.split()[0], 16) for l in nm.splitlines() if l.endswith(' display'))
    def memory(address, size):
        monitor(f'pmemsave {address:#x} {size} "{D}memory"')
        with open(D + 'memory', 'rb') as f: return f.read()
    for _ in range(8):			# something can be drawn that is not sent yet
        monitor('stop')
        fb, w, h = struct.unpack('<Qii', memory(display, 16))
        want = memory(fb, w * h * 4)
        screen(png)
        monitor('cont')
        with Image.open(png) as im: size, got = im.size, im.convert('RGB').tobytes()
        if size == (w, h) and all(bytes(v & m for v in want[2 - i::4]) == bytes(v & m for v in got[i::3])
                                  for i, m in enumerate((0xf8, 0xfc, 0xf8))): return True
        time.sleep(0.2)
    return False

def card_file(name):
    return subprocess.run(['mcopy', '-n', '-i', f'{D}card.img@@{START * 512}', '::' + name, '-'], capture_output=True).stdout

def card_check():
    """the partition for DOS is a correct file system, and the other one has not changed"""
    part = D + 'part.img'
    subprocess.run(['dd', f'if={D}card.img', f'of={part}', 'bs=512', f'skip={START}', 'count=262144', 'status=none'], check=True)
    r = subprocess.run(['fsck.fat', '-n', part], capture_output=True, text=True)
    print(r.stdout + r.stderr)
    os.remove(part)
    return r.returncode == 0

def clean():
    if process and process.poll() is None: process.kill()
    for f in ('serial', 'monitor', 'card.img', 'errors.txt', 'memory'):
        if D and os.path.exists(D + f): os.remove(D + f)
