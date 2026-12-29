/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#define M_PI 3.14159265358979323846
#define M_LN2 0.69314718055994530942
#define HUGE_VAL __builtin_inf()
double fabs(double x);
double sqrt(double x);
double floor(double x);
double ceil(double x);
double fmod(double x, double y);
double ldexp(double x, int e);
double frexp(double x, int *e);
double sin(double x);
double cos(double x);
double tan(double x);
double atan(double x);
double atan2(double y, double x);
double acos(double x);
double asin(double x);
double exp(double x);
double log(double x);
double log10(double x);
double pow(double x, double y);
