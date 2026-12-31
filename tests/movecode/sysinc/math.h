/* the module's own math: what kmath.c defines for the engine's movement code, fmod, which q_shared.h names in an
 * inline function the module never calls, and isnan and isfinite, which the compiler gives */
double sin (double); double cos (double); double atan2 (double, double); double sqrt (double); double fabs (double);
double fmod (double, double);
#define isnan(x) __builtin_isnan (x)
#define isfinite(x) __builtin_isfinite (x)
