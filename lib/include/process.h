#pragma once
#include <stdlib.h>
/* run a program and wait; returns its exit code, or -1. args: the command line as one string */
int spawn_cmdline(const char *program, const char *args);
