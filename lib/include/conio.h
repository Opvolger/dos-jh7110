/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
int getch(void);
int getche(void);
int kbhit(void);
int putch(int c);
int cputs(const char *s);
void clrscr(void);
void gotoxy(int x, int y);	/* from 1 */
int wherex(void);
int wherey(void);
