#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

const std::unordered_map<uint8_t, char>& get_charset();
const std::unordered_map<char, uint8_t>& get_rev_charset();

struct AssembleResult {
    std::vector<uint8_t> code;
    std::vector<uint8_t> data;
    std::unordered_map<std::string, uint16_t> symbols;
};

AssembleResult assemble(const std::string& source);
std::string disassemble(const std::vector<uint8_t>& code);

class VM {
public:
    VM();
    VM(int size, const std::string& input_text);
    void load(const std::vector<uint8_t>& code, const std::vector<uint8_t>& data = {});
    void run(bool trace = false);

    std::vector<uint8_t> mem;       // 64KB 内存
    std::array<uint16_t, 8> regs{}; // R0-R7，16位寄存器
    uint16_t pc = 0;
    uint16_t sp = 0xFFFF;
    uint16_t data_end = 0;
    bool zf = false;
    bool cf = false;                // 借位/进位标志 (用于大小比较)
    bool halted = false;
    int steps = 0;
    int max_steps = 100000;
    std::string output;

private:
    void step(bool trace);
    void push(uint16_t value);
    uint16_t pop();
    uint8_t readch();

    std::string input_text;
    size_t input_pos = 0;
    bool use_stdin = true;
    
    uint8_t read_u8() { return mem[pc++]; }
    uint16_t read_u16() { uint16_t v = mem[pc] | (mem[pc+1] << 8); pc += 2; return v; }
    void write_u16(uint16_t addr, uint16_t val) {
        mem[addr] = val & 0xFF;
        mem[addr+1] = (val >> 8) & 0xFF;
    }
};