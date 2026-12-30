#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# hub.py socket [loss%]: a network between programs in "dosrun -n socket", with DHCP (10.0.0.1, 10.0.0.2 ...)
# UDP to other addresses goes out from this computer; passt cannot do that for Quake, whose server answers from a new port
import os
import random
import select
import socket
import struct
import sys

path=sys.argv[1]; loss=float(sys.argv[2])/100 if len(sys.argv)>2 else 0
if os.path.exists(path): os.unlink(path)
L=socket.socket(socket.AF_UNIX); L.bind(path); L.listen(8)
clients={}; leases={}
def csum(b):
    s=sum(struct.unpack('>%dH'%(len(b)//2),b)); s=(s&0xffff)+(s>>16); s+=s>>16; return ~s&0xffff
def dhcp(f):
    b=f[42:]; mac=b[28:34]; o=240; opt={}
    while o<len(b) and b[o]!=255:
        if b[o]==0: o+=1; continue
        opt[b[o]]=b[o+2:o+2+b[o+1]]; o+=2+b[o+1]
    t=opt.get(53,b'\0')[0]
    if t not in(1,3): return None
    ip=bytes([10,0,0,leases.setdefault(mac,len(leases)+1)]); me=bytes([10,0,0,254])
    r=b'\2\1\6\0'+b[4:8]+b'\0'*8+ip+me+b'\0'*4+b[28:44]+b'\0'*192+b'\x63\x82\x53\x63'
    r+=bytes([53,1,2 if t==1 else 5,54,4])+me+b'\x33\4\0\0\x0e\x10\1\4\xff\xff\xff\0\3\4'+me+b'\6\4'+me+b'\xff'
    u=struct.pack('>HHHH',67,68,8+len(r),0)+r
    h=struct.pack('>BBHHHBBH',0x45,0,20+len(u),0,0,64,17,0)+me+b'\xff'*4
    h=h[:10]+struct.pack('>H',csum(h))+h[12:]
    print('lease',ip[3],flush=True)
    return b'\xff'*6+b'\2\0\0\0\0\xfe\x08\0'+h+u
out={}
def ether(ip,port,c,mac,cip,cport,data):
    u=struct.pack('>HHHH',port,cport,8+len(data),0)+data
    h=struct.pack('>BBHHHBBH',0x45,0,20+len(u),0,0,64,17,0)+ip+cip; h=h[:10]+struct.pack('>H',csum(h))+h[12:]
    send(c,mac+b'\2\0\0\0\0\xfe\x08\0'+h+u)
def gateway(s,f):
    if f[12:14]==b'\x08\x06' and f[21]==1 and f[38:42]==bytes([10,0,0,254]):
        send(s,f[6:12]+b'\2\0\0\0\0\xfe'+f[12:20]+b'\0\2'+b'\2\0\0\0\0\xfe'+f[38:42]+f[22:32]); return True
    if f[12:14]==b'\x08\0' and f[23]==17 and f[30] not in (10,255):
        sp,dp,l=struct.unpack('>HHH',f[34:40]); k=(s,sp)
        if k not in out:
            u=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); out[k]=u; back[u]=(s,f[6:12],f[26:30],sp)
        out[k].sendto(f[42:34+l],(socket.inet_ntoa(f[30:34]),dp)); return True
back={}
def send(c,f):
    try: c.sendall(struct.pack('>I',len(f))+f)
    except OSError: pass
while True:
    for s in select.select([L]+list(clients)+list(back),[],[],1)[0]:
        if s is L: c,_=L.accept(); clients[c]=b''; continue
        if s in back:
            d,a=s.recvfrom(4096); c,m,ip,p=back[s]; ether(socket.inet_aton(a[0]),a[1],c,m,ip,p,d); continue
        try: d=s.recv(65536)
        except OSError: d=b''
        if not d: del clients[s]; print('gone',flush=True); continue
        b=clients[s]+d
        while len(b)>=4 and len(b)>=4+int.from_bytes(b[:4],'big'):
            n=int.from_bytes(b[:4],'big'); f=b[4:4+n]; b=b[4+n:]
            if f[12:14]==b'\x08\0' and f[23]==17 and f[34:38]==b'\0\x44\0\x43':
                r=dhcp(f)
                if r: send(s,r)
                continue
            if gateway(s,f): continue
            if random.random()<loss: continue
            for c in clients:
                if c is not s: send(c,f)
        clients[s]=b
