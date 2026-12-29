/* SPDX-License-Identifier: GPL-2.0-or-later */
#undef assert
#ifdef NDEBUG
#define assert(x) ((void)0)
#else
_Noreturn void _assert_failed(const char *what, const char *file, int line);
#define assert(x) ((x) ? (void)0 : _assert_failed(#x, __FILE__, __LINE__))
#endif
