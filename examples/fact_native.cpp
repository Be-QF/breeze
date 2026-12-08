#include <iostream>
#include <fstream>
#include <string>
#include <cstdint>

uint16_t R[8] = {0};
uint8_t mem[65536] = {0};
uint16_t sp = 0xFFFF;
bool zf = false, cf = false;
void push16(uint16_t v) { sp -= 2; mem[sp] = v & 0xFF; mem[sp + 1] = (v >> 8) & 0xFF; }
uint16_t pop16() { uint16_t v = mem[sp] | (mem[sp + 1] << 8); sp += 2; return v; }

int main() {
    uint32_t steps = 0;
    uint16_t pc = 0;
    while (true) {
        if (++steps > 100000) { std::cout << "Max steps reached\n"; break; }
        switch (pc) {
            case 0: // MOVI R0, 5
                R[0] = 5; pc += 4; break;
            case 4: // CALL 0xa
                push16(pc + 3); pc = 10; break;
            case 7: // PRINT R2
                std::cout << "PRINT: R2 = " << R[2] << "\n"; pc += 2; break;
            case 9: // HALT
                return 0;
            case 10: // MOVI R1, 0
                R[1] = 0; pc += 4; break;
            case 14: // CMP R0, R1
                zf = (R[0] == R[1]); cf = (R[0] < R[1]); pc += 2; break;
            case 16: // JZ 0x1f
                if (zf) pc = 31; else pc += 3; break;
            case 19: // PUSH R0
                push16(R[0]); pc += 2; break;
            case 21: // DEC R0
                R[0] = (R[0] - 1) & 0xFFFF; pc += 2; break;
            case 23: // CALL 0xa
                push16(pc + 3); pc = 10; break;
            case 26: // POP R0
                R[0] = pop16(); pc += 2; break;
            case 28: // MUL R2, R0
                R[2] = (R[2] * R[0]) & 0xFFFF; pc += 2; break;
            case 30: // RET
                pc = pop16(); break;
            case 31: // MOVI R2, 1
                R[2] = 1; pc += 4; break;
            case 35: // RET
                pc = pop16(); break;
            default: return 0;
        }
    }
    return 0;
}
