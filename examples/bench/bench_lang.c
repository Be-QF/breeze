// bench_lang.c —— 与 bench_lang.bz 等价的 C 版本
//   gcc -O2 bench_lang.c -o bench_lang.exe
#include <stdint.h>
#include <stdio.h>

int main(void) {
    int64_t sum = 0;
    int64_t limit = 10000000;
    for (int64_t i = 0; i < limit; ++i) {
        sum += i;
    }
    printf("%lld\n", (long long)sum);
    return 0;
}
