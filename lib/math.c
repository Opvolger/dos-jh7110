// SPDX-License-Identifier: GPL-2.0-or-later
/* Mathematical functions, exact to about 15 digits */
#include <math.h>
#include <stdint.h>

static uint64_t bits(double x)
{
	union { double d; uint64_t u; } v = { x };

	return v.u;
}

static double from_bits(uint64_t u)
{
	union { uint64_t u; double d; } v = { u };

	return v.d;
}

double fabs(double x) { return __builtin_fabs(x); }

double sqrt(double x)
{
	double r;

	asm("fsqrt.d %0, %1" : "=f"(r) : "f"(x));
	return r;
}

double floor(double x)
{
	long i;

	if (!(fabs(x) < 0x1p52))	/* already a whole number, infinite or NaN */
		return x;
	i = x;
	return i > x ? i - 1 : i ? i : x < 0 ? -1 : x * 0;
}

double ceil(double x) { return -floor(-x); }

double ldexp(double x, int e)
{
	for (; e > 1000; e -= 1000)
		x *= 0x1p1000;
	for (; e < -1000; e += 1000)
		x *= 0x1p-1000;
	return x * from_bits((uint64_t)(e + 1023) << 52);
}

/* x = result * 2^*e, 0.5 <= result < 1 */
double frexp(double x, int *e)
{
	int shift = 0;

	*e = 0;
	if (x == 0 || !(fabs(x) < HUGE_VAL))
		return x;
	if (fabs(x) < 0x1p-1022)
		x *= 0x1p54, shift = 54;
	*e = (int)(bits(x) >> 52 & 0x7ff) - 1022 - shift;
	return from_bits((bits(x) & ~(0x7fful << 52)) | 1022ul << 52);
}

double fmod(double x, double y)
{
	double a = fabs(x), b = fabs(y);

	if (!(b > 0) || !(a < HUGE_VAL) || x != x)
		return 0.0 / 0.0;
	while (a >= b) {
		int ea, eb;
		double t;
		frexp(a, &ea), frexp(b, &eb);
		t = ldexp(b, ea - eb);
		a -= t > a ? t / 2 : t;
	}
	return x < 0 ? -a : a;
}

/* ---- sine and cosine: bring x to -pi/4 .. pi/4, then a series ---- */

static double sin_part(double x)
{
	double q = x * x;

	return x + x * q * (-1.0 / 6 + q * (1.0 / 120 + q * (-1.0 / 5040 + q * (1.0 / 362880 +
	       q * (-1.0 / 39916800 + q * (1.0 / 6227020800 + q * (-1.0 / 1307674368000)))))));
}

static double cos_part(double x)
{
	double q = x * x;

	return 1 - q / 2 + q * q * (1.0 / 24 + q * (-1.0 / 720 + q * (1.0 / 40320 +
	       q * (-1.0 / 3628800 + q * (1.0 / 479001600 + q * (-1.0 / 87178291200))))));
}

static double quarter(double x, int add)
{
	double n = floor(x * (2 / M_PI) + 0.5);

	/* pi/2 in two parts, so that nothing is lost for the usual values of x */
	x = (x - n * 0x1.921fb544p+0) - n * 0x1.0b4611a626331p-34;
	switch (((long)n + add) & 3) {
	case 0: return sin_part(x);
	case 1: return cos_part(x);
	case 2: return -sin_part(x);
	default: return -cos_part(x);
	}
}

double sin(double x) { return quarter(x, 0); }
double cos(double x) { return quarter(x, 1); }
double tan(double x) { return sin(x) / cos(x); }

double atan(double x)
{
	double a = fabs(x), base = 0, q, s = 0;

	if (a > 1) {
		base = M_PI / 2;
		a = -1 / a;
	}
	/* two times: atan(a) = 2 atan(a / (1 + sqrt(1 + a^2))) */
	for (int i = 0; i < 2; i++)
		a = a / (1 + sqrt(1 + a * a));
	q = a * a;
	for (int i = 21; i > 0; i -= 2)
		s = 1.0 / i - q * s;
	base += 4 * a * s;
	return x < 0 ? -base : base;
}

double atan2(double y, double x)
{
	if (x == 0)
		return y > 0 ? M_PI / 2 : y < 0 ? -M_PI / 2 : 0;
	return atan(y / x) + (x > 0 ? 0 : y < 0 ? -M_PI : M_PI);
}

double asin(double x) { return atan2(x, sqrt((1 - x) * (1 + x))); }
double acos(double x) { return atan2(sqrt((1 - x) * (1 + x)), x); }

/* ---- powers and logarithms ---- */

double exp(double x)
{
	double n = floor(x / M_LN2 + 0.5), s = 1, t;

	if (x > 709.79)
		return HUGE_VAL;
	if (x < -745.2)
		return 0;
	t = (x - n * 0x1.62e42fee00000p-1) - n * 0x1.a39ef35793c76p-33;
	for (int i = 14; i > 0; i--)
		s = 1 + s * t / i;
	return ldexp(s, n);
}

double log(double x)
{
	double m, t, q, s = 0;
	int e;

	if (x <= 0)
		return x < 0 ? 0.0 / 0.0 : -HUGE_VAL;
	if (!(x < HUGE_VAL))
		return x;
	m = frexp(x, &e);
	if (m < 0.70710678118654752440)
		m *= 2, e--;
	t = (m - 1) / (m + 1), q = t * t;
	for (int i = 21; i > 0; i -= 2)
		s = 1.0 / i + q * s;
	return e * 0x1.62e42fee00000p-1 + (2 * t * s + e * 0x1.a39ef35793c76p-33);
}

double log10(double x) { return log(x) * 0.43429448190325182765; }

double pow(double x, double y)
{
	long n = fabs(y) < 1024 ? (long)y : 0;

	if (y == 0)
		return 1;
	if (n == y) {			/* whole numbers: exact as long as possible */
		double r = 1, b = x;
		for (unsigned long k = n < 0 ? -n : n; k; k >>= 1, b *= b)
			if (k & 1)
				r *= b;
		return n < 0 ? 1 / r : r;
	}
	if (x == 0)
		return y > 0 ? 0 : HUGE_VAL;
	if (x < 0)			/* only whole powers exist; a large one is always whole */
		return y != floor(y) ? 0.0 / 0.0 :
		       fmod(y, 2) ? -exp(y * log(-x)) : exp(y * log(-x));
	return exp(y * log(x));
}
