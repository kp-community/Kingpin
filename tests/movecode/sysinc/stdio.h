#include <stddef.h>
#include <stdarg.h>
typedef struct kp_FILE FILE;
int printf (const char *, ...); int sprintf (char *, const char *, ...); int snprintf (char *, size_t, const char *, ...);
int vsnprintf (char *, size_t, const char *, va_list); int vsprintf (char *, const char *, va_list);
