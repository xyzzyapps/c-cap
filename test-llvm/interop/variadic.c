#include <stdarg.h>

int c_sum(int n, ...) {
    va_list ap;
    int s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++)
        s += va_arg(ap, int);
    va_end(ap);
    return s;
}

double c_dsum(int n, ...) {
    va_list ap;
    double s = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++)
        s += va_arg(ap, double);
    va_end(ap);
    return s;
}

extern int ccap_sum(int n, ...);
extern double ccap_dsum(int n, ...);

int c_call_ccap_va(void) {
    return ccap_sum(3, 10, 20, 30);
}
