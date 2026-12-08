#include "breeze/breeze.h"
#include <iostream>
#include <stdexcept>
#include <iomanip>
#include <fstream>

VM::VM() : mem(65536, 0) {}

VM::VM(int size, const std::string& input_text)
    : mem(size, 0), input_text(input_text), use_stdin(false) {}

void VM::load(const std::vector<uint8_t>& code, const std::vector<uint8_t>& data) {
    if (code.size() + data.size() > mem.size()) throw std::runtime_error("Program too large");
    for (size_t i = 0; i < code.size(); i++) mem[i] = code[i];
    for (size_t i = 0; i < data.size(); i++) mem[code.size() + i] = data[i];
    data_end = static_cast<uint16_t>(code.size() + data.size());
    sp = 0xFFFF;
}

void VM::run(bool trace) {
    while (!halted && steps < max_steps) {
        if (trace) {
            std::cout << "PC=0x" << std::hex << std::setw(4) << std::setfill('0') << pc
                      << " SP=0x" << std::setw(4) << sp << std::dec
                      << " R=[" << regs[0] << "," << regs[1] << "," << regs[2] << "," << regs[3]
                      << "," << regs[4] << "," << regs[5] << "," << regs[6] << "," << regs[7] << "] ZF=" << zf << "\n";
        }
        step(trace);
        steps++;
    }
    if (steps >= max_steps) std::cout << "Warning: Max steps reached, infinite loop?\n";
}

// 辅助函数：从虚拟内存中读取 C 风格字符串
static std::string read_cstr(std::vector<uint8_t>& mem, uint16_t addr) {
    std::string s;
    while (addr < mem.size() && mem[addr] != 0) {
        s += (char)mem[addr];
        addr++;
    }
    return s;
}

uint8_t VM::readch() {
    if (!use_stdin) {
        if (input_pos < input_text.size()) return static_cast<uint8_t>(input_text[input_pos++]);
        return 0;
    }
    char c;
    if (std::cin.get(c)) return static_cast<uint8_t>(c);
    return 0;
}

void VM::push(uint16_t v) {
    sp -= 2;
    if (sp < data_end) { std::cout << "Error: Stack overflow\n"; halted = true; return; }
    write_u16(sp, v);
}

uint16_t VM::pop() {
    if (sp >= 0xFFFE) { std::cout << "Error: Stack underflow\n"; halted = true; return 0; }
    uint16_t v = mem[sp] | (mem[sp+1] << 8);
    sp += 2;
    return v;
}

void VM::step(bool trace) {
    uint8_t op = read_u8();
    
    auto get_rd_rs = [&]() {
        uint8_t b = read_u8();
        return std::make_pair<uint8_t, uint8_t>((b >> 3) & 0x07, b & 0x07);
    };

    switch (op) {
        case 0x00: halted = true; break; // HALT
        case 0x01: pc = pop(); break;    // RET
        case 0x02: break;                // NOP
        
        case 0x10: pc = read_u16(); break; // JMP
        case 0x11: { uint16_t addr = read_u16(); if (zf) pc = addr; break; } // JZ
        case 0x12: { uint16_t addr = read_u16(); if (!zf) pc = addr; break; } // JNZ
        case 0x13: { uint16_t addr = read_u16(); push(pc); pc = addr; break; } // CALL
        
        case 0x14: { uint16_t addr = read_u16(); if (cf) pc = addr; break; } // JLT
        case 0x15: { uint16_t addr = read_u16(); if (!cf && !zf) pc = addr; break; } // JGT
        case 0x16: { uint16_t addr = read_u16(); if (cf || zf) pc = addr; break; } // JLE
        case 0x17: { uint16_t addr = read_u16(); if (!cf) pc = addr; break; } // JGE
        
        case 0x20: { auto r = get_rd_rs(); regs[r.first] = regs[r.second]; break; } // MOV
        case 0x21: { // MOVI
            uint8_t rd = read_u8() & 0x07;
            regs[rd] = read_u16();
            break;
        }
        case 0x22: { auto r = get_rd_rs(); regs[r.first] = mem[regs[r.second]]; zf = (regs[r.first] == 0); break; } // LOAD
        case 0x23: { // LOADW
            auto r = get_rd_rs(); 
            uint16_t addr = regs[r.second];
            regs[r.first] = mem[addr] | (mem[addr+1] << 8);
            zf = (regs[r.first] == 0);
            break;
        }
        case 0x24: { auto r = get_rd_rs(); mem[regs[r.second]] = regs[r.first] & 0xFF; break; } // STORE
        case 0x25: { auto r = get_rd_rs(); write_u16(regs[r.second], regs[r.first]); break; } // STOREW
        
        case 0x28: { uint8_t rd = read_u8() & 0x07; push(regs[rd]); break; } // PUSH
        case 0x29: { uint8_t rd = read_u8() & 0x07; regs[rd] = pop(); break; } // POP
        
        case 0x30: { auto r = get_rd_rs(); regs[r.first] = (regs[r.first] + regs[r.second]) & 0xFFFF; break; } // ADD
        case 0x31: { auto r = get_rd_rs(); regs[r.first] = (regs[r.first] - regs[r.second]) & 0xFFFF; break; } // SUB
        case 0x32: { auto r = get_rd_rs(); regs[r.first] = (regs[r.first] * regs[r.second]) & 0xFFFF; break; } // MUL
        case 0x33: { auto r = get_rd_rs(); if(regs[r.second]!=0) regs[r.first] /= regs[r.second]; break; } // DIV
        
        case 0x34: { // CMP
            auto r = get_rd_rs(); 
            zf = (regs[r.first] == regs[r.second]); 
            cf = (regs[r.first] < regs[r.second]); 
            break; 
        }
        
        case 0x35: { uint8_t rd = read_u8() & 0x07; regs[rd] = (regs[rd] + 1) & 0xFFFF; break; } // INC
        case 0x36: { uint8_t rd = read_u8() & 0x07; regs[rd] = (regs[rd] - 1) & 0xFFFF; break; } // DEC
        
        case 0x40: { auto r = get_rd_rs(); regs[r.first] &= regs[r.second]; break; } // AND
        case 0x41: { auto r = get_rd_rs(); regs[r.first] |= regs[r.second]; break; } // OR
        case 0x42: { auto r = get_rd_rs(); regs[r.first] ^= regs[r.second]; break; } // XOR
        case 0x43: { auto r = get_rd_rs(); regs[r.first] <<= (regs[r.second] & 0x0F); break; } // SHL
        case 0x44: { auto r = get_rd_rs(); regs[r.first] >>= (regs[r.second] & 0x0F); break; } // SHR
        
        case 0x50: { uint8_t rd = read_u8() & 0x07; std::cout << "PRINT: R" << (int)rd << " = " << regs[rd] << "\n"; break; } // PRINT
        case 0x51: { // PRINTCH
            uint8_t rd = read_u8() & 0x07; 
            auto& cs = get_charset();
            auto f = cs.find(regs[rd] & 0xFF);
            char c = f != cs.end() ? f->second : '?';
            std::cout << c << std::flush; output += c;
            break;
        }
        case 0x52: { uint8_t rd = read_u8() & 0x07; regs[rd] = readch(); zf = (regs[rd] == 0); break; } // READCH
        
        case 0x60: { // SYSCALL
            uint16_t syscall_num = regs[0];
            std::string filename = read_cstr(mem, regs[1]);
            
            // --- 调试打印 ---
            std::cout << "[Debug] SYSCALL " << syscall_num << ", file: '" << filename << "'\n";

            if (syscall_num == 1) { // SYS_READFILE
                std::ifstream file(filename, std::ios::binary);
                if (!file) { 
                    std::cout << "[Debug] Failed to open file: " << filename << "\n";
                    regs[4] = 0xFFFF; 
                    break; 
                }
                file.seekg(0, std::ios::end);
                std::streamsize size = file.tellg();
                file.seekg(0, std::ios::beg);
                if (size < 0 || static_cast<size_t>(regs[2]) + static_cast<size_t>(size) > mem.size()) { 
                    regs[4] = 0xFFFF; 
                    break; 
                }
                file.read((char*)&mem[regs[2]], size);
                regs[4] = (uint16_t)size;
            } else if (syscall_num == 2) { // SYS_WRITEFILE
                std::ofstream file(filename, std::ios::binary);
                if (!file) { 
                    std::cout << "[Debug] Failed to open file for writing: " << filename << "\n";
                    regs[4] = 0xFFFF; 
                    break; 
                }
                file.write((char*)&mem[regs[2]], regs[3]);
                regs[4] = regs[3];
            } else {
                regs[4] = 0xFFFF;
            }
            break;
        }
        
        default:
            std::cout << "Error: Unknown opcode 0x" << std::hex << (int)op << " at PC=0x" << (pc-1) << "\n";
            halted = true;
            break;
    }
}