/* mylib.c — a simple C library to demonstrate xfawa FFI.
 *
 * Compile: gcc -shared -fPIC -o libmylib.so mylib.c
 *       or cl /LD mylib.c /Fe:mylib.dll
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* Add two integers — the "hello world" of FFI */
int my_add(int a, int b) {
    return a + b;
}

/* Multiply a double by a scale factor */
double my_scale(double value, double factor) {
    return value * factor;
}

/* Greet someone by name, return a heap-allocated string (caller frees) */
const char* my_greet(const char* name) {
    static char buffer[256];
    snprintf(buffer, sizeof(buffer), "Hello, %s! Welcome to xfawa FFI.", name);
    return buffer;
}

/* Fill an array with the Fibonacci sequence */
void my_fibonacci(int* out, int count) {
    if (count <= 0) return;
    out[0] = 0;
    if (count > 1) out[1] = 1;
    for (int i = 2; i < count; i++) {
        out[i] = out[i - 1] + out[i - 2];
    }
}

/* Sum an array of ints (demonstrates reading a xfawa array from C) */
int my_array_sum(const int* data, int count) {
    int sum = 0;
    for (int i = 0; i < count; i++) {
        sum += data[i];
    }
    return sum;
}

/* Return a struct-like result via out-params (demonstrates ptr writes) */
void my_divmod(int a, int b, int* quotient, int* remainder) {
    if (b == 0) {
        *quotient = 0;
        *remainder = 0;
        return;
    }
    *quotient = a / b;
    *remainder = a % b;
}

/* Reverse a string in-place (modifies a xfawa string's buffer) */
void my_reverse(char* s, int len) {
    for (int i = 0; i < len / 2; i++) {
        char tmp = s[i];
        s[i] = s[len - 1 - i];
        s[len - 1 - i] = tmp;
    }
}

/* Get the version of this library */
int mylib_version(void) {
    return 1;
}