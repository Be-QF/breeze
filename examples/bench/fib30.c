// fib30.c —— 等价 C 版本
//   gcc -O2 fib30.c -o fib30.exe
#include <stdio.h>

static long fib(long n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

int main(void) {
    printf("%ld\n", fib(30));
    return 0;
}
