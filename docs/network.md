# Network

```text
DHCP.EXE, PING.EXE, HTGET.EXE     net/*.c
lwIP (TCP/IP, a library in each program)   net/lwip (submodule, not changed), net/port/
        | INT 60h: whole Ethernet frames
kernel/net.c            INT 60h, for all boards
kernel/jh7110/net.c     Ethernet controller 0 and its PHY
```

As in the days of DOS, the kernel has only a "packet driver", and TCP/IP is a part of each program. So the board
answers a ping only while a network program runs.

## Use it

With a network cable, DOS gets an address from your router (DHCP) when a program needs one:

```text
dhcp                                              shows the address
ping github.com
htget http://192.168.1.10:8000/game.exe c:\game.exe  copies a file from a web server
```

For the last one, `python3 -m http.server` in a directory on your PC is enough. Only `http://`, not `https://`.

Quake and Quake II can be played with others on the same network, on another board or on a PC. `192.168.1.40` is the
address of the computer that started the game:

```text
quake2 +set deathmatch 1 +set maxclients 4 +map q2dm1       start a game (or in the menu: Multiplayer)
quake2 +connect 192.168.1.40                                join it
quake -listen 4 +deathmatch 1 +map dm3
quake +connect 192.168.1.40
```

In the menus, Quake II lists games under *Multiplayer*, *Join network server*, and Quake under *Multiplayer*, *Join a
game*, *TCP/IP*. A PC needs a version that still speaks the original protocol: Yamagi Quake II works with ours. The
firewall of a PC that starts a game must let in UDP port 27910 (Quake II) or 26000 (Quake).

**Only play with people you trust, not on the internet.** This is network code from 1996 and 1997, and DOS has no
protection between programs: we fixed errors that we found, but there are certainly more.

## Hardware

- Controller 0 of the JH7110 at `0x16030000`: Synopsys DesignWare MAC 5.20. Registers and descriptors as in Linux
  (`drivers/net/ethernet/stmicro/stmmac/dwmac4*`).
- PHY: Motorcomm YT8531, address 0, over RGMII. The settings come from the device tree of the VisionFive 2 Lite: 1.5 ns
  delay in both directions, inverted transmit clock at 100 and 1000 Mbit/s, transmit clock taken from the PHY.
- U-Boot does not use the network when DOS starts from the NVMe disk, so the driver sets up everything itself. Only the
  hardware address comes from U-Boot, in the device tree (`local-mac-address`).
- The controller can only be reset while the PHY gives a clock. The driver therefore starts it when there is a link; the
  clock interrupt looks for that every half second. After a start it takes some seconds before the link is there.
- No interrupts: 128 receive buffers, that programs empty with INT 60h. If they are full, frames are lost. The driver
  does not ask the other side to wait, because without a running program that would block the switch.

The Milk-V Duo S has an older controller with its own driver, `kernel/sg2000/net.c`; see `docs/milkv-duo-s.md`. The Milk-V Jupiter has another kind: `kernel/k1/net.c`.

## INT 60h

The numbers are those of the packet driver specification where a function exists there. In that specification the driver
calls a function of the program for each frame; here the program asks for it. Pointers are flat addresses in SI and DI.

| AH | Function |
| --- | --- |
| 01h | driver there? AX = 0, BX = version, CH = 1 (Ethernet) |
| 04h | send the CX bytes at SI: a whole frame, without checksum |
| 06h | copy the hardware address (6 bytes) to DI |
| F0h | AX = speed in Mbit/s, 0 without cable; BX = 1 for full duplex |
| F1h | copy the next received frame to DI, CX = size of the buffer. Returns CX = size, 0 if there is none; never waits |
| F2h | forget all received frames |
| F3h | AL = 0 get, 1 set: at most 64 bytes at DI that the driver keeps for the programs |

After an error the carry flag is set, and DH = 11 (no such function, or no network) or 12 (cannot send).

`net/port/dosnet.c` keeps the address from DHCP with function F3h, so that only the first program has to ask for one.

## Games

`net/port/dosudp.h` is a small UDP interface without the headers of lwIP, because their names clash with those of games.
Nothing in it waits, except the start of the network and looking up a name.

- Quake: `source/net_riscvdos.c`, with id Software's `net_dgrm.c` on top. `ban` is left out.
- Quake II: `riscvdos/net_riscvdos.c`, in place of `net/net_loopback.c`.

Both start the network only when a game with others needs it, so one player does not need a cable.

## Tests without the board

`games/test/dosrun -r -n socket` connects INT 60h to [passt](https://passt.top), which gives a program a real network
without administrator rights. So everything except `kernel/jh7110/net.c` can be tried on a PC:

```bash
passt -f -s /tmp/net &
qemu-riscv64-static build/games/dosrun -r -n /tmp/net build/programs/PING.EXE 192.168.1.1
```

Each running `dosrun` has its own hardware address. For games against each other, `games/test/hub.py` takes the place of
`passt`: it connects all programs that use the same socket, gives them the addresses 10.0.0.1, 10.0.0.2 and so on, and can
lose a part of the packets. UDP to other addresses goes out through the PC, so a copy on the PC can also join a game on the
board (`+connect` with the address of the board); with `passt` that works for Quake II but not for Quake:

```bash
games/test/hub.py /tmp/hub 10 &                               # 10% is lost
qemu-riscv64-static build/games/dosrun -r -n /tmp/hub -d /path/to/quake build/games/QUAKE.EXE -listen 4 +map dm3
qemu-riscv64-static build/games/dosrun -r -n /tmp/hub -d /path/to/copy build/games/QUAKE.EXE +connect 10.0.0.1
```
