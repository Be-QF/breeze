// bench_loop.c —— 与 bench_loop.bz 等价的 C 版本，用来量 Flame 的"原生码倍率"
//   构建： gcc -O2 bench_loop.c -o bench_loop.exe
#include <stdint.h>
#include <stdio.h>

int main(void) {
    uint16_t sum = 0;
    for (uint32_t outer = 0; outer < 1000; ++outer) {
        for (uint32_t i = 0; i < 65535; ++i) {
            sum = (uint16_t)(sum + i);
        }
    }
    printf("%u\n", (unsigned)sum);
    return 0;
}
