// SPDX-License-Identifier: GPL-2.0-or-later
/* Host test of kernel/keyboard.c (included without its #include lines): make testhost */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
struct frame{uint64_t a0,a1,a2,a3,a4,a5,a6;};
static uint64_t now;
#define TIMER_MS 4000
#define csr_read(r) (now+=100)
#define csr_set(a,b)
#define csr_clear(a,b)
static int ser=-1; int uart_get(void){int c=ser;ser=-1;return c;}
void sound_stop(void){} void screen_update(int n){} void screen_idle(void){} void mouse_reset(void){} void restart(void){puts("RESTART");}
#include "kb.inc"
static int bad;
static void k(int s,int ext,int mod,int modext,int want){
 if(mod)key_event(mod,modext?2:0); key_event(s,ext?2:0); int v=peek_key(); key=-1; key_event(s,(ext?2:0)|1); if(mod)key_event(mod,(modext?2:0)|1);
 if(v!=want){printf("FAIL scan %x ext %d mod %x: %04x want %04x\n",s,ext,mod,v,want);bad++;}
}
int main(){
 k(0x1e,0,0,0,0x1e61);k(0x1e,0,0x2a,0,0x1e41);k(0x1e,0,0x1d,0,0x1e01);k(0x1e,0,0x38,0,0x1e00);
 k(2,0,0x36,0,0x0221);k(2,0,0x38,0,0x7800);k(0x2e,0,0x1d,1,0x2e03);
 k(0x48,1,0,0,0x4800);k(0x4b,1,0x1d,0,0x7300);k(0x48,0,0,0,0x4800);k(0x4a,0,0,0,0x4a2d);k(0x53,1,0,0,0x5300);
 k(0x1c,0,0,0,0x1c0d);k(0x1c,1,0,0,0x1c0d);k(0x39,0,0,0,0x3920);k(0x0f,0,0x2a,0,0x0f00);k(0x3b,0,0,0,0x3b00);k(0x3b,0,0x2a,0,0x5400);k(0x44,0,0x1d,0,0x6700);k(0x3b,0,0x38,0,0x6800);
 k(0x57,0,0,0,0x8500);k(0x58,0,0x2a,0,0x8800);k(0x01,0,0,0,0x011b);k(0x35,1,0,0,0x352f);k(0x35,0,0x2a,0,0x353f);k(0x28,0,0x2a,0,0x2822);k(0x2b,0,0x2a,0,0x2b7c);k(0x29,0,0x2a,0,0x297e);k(0x46,1,0x1d,0,3);
 k(0x0e,0,0,0,0x0e08);k(0x37,0,0,0,0x372a);
 key_event(0x3a,0);key_event(0x3a,1);k(0x1e,0,0,0,0x1e41);k(0x1e,0,0x2a,0,0x1e61);k(2,0,0,0,0x231);key_event(0x3a,0);key_event(0x3a,1);
 key_event(0x45,0);key_event(0x45,1);k(0x48,0,0,0,0x4838);k(0x48,0,0x2a,0,0x4800);k(0x48,1,0,0,0x4800);if(key_lights()!=1)bad++;key_event(0x45,0);
 struct frame f; int ev[8],n=0; f.a0=0xf000;int16(&f);
 key_event(0x1d,2);key_event(0x48,2);key_event(0x48,3); for(;n<8;n++){f.a0=0xf000;int16(&f);if(!(ev[n]=f.a0))break;}
 if(n!=3||ev[0]!=0x11d||ev[1]!=0x148||ev[2]!=0x348){puts("FAIL events");bad++;}
 f.a0=0xf200;f.a1=0x11d;int16(&f);if(f.a0!=1)bad++,puts("FAIL down");
 ser='w';f.a0=0xf000;int16(&f);if(f.a0!=0x11)bad++,puts("FAIL ser");f.a0=0xf000;int16(&f);if(f.a0)bad++;now+=500000;f.a0=0xf000;int16(&f);if(f.a0!=0x211)bad++,printf("FAIL rel %lx\n",f.a0);
 program_ended(); if(event_mode)bad++;
 key_event(0x38,0);key_event(0x53,2);key_restart();
 printf("%d failures\n",bad); return bad;}
