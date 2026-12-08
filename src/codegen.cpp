// Breeze toolchain - AOT code generation (Breeze -> C++ -> native EXE)
// Part of Breeze 0.4.0. See LICENSE / README.md.

#include "breeze/breeze.h"
#include "breeze/commands.h"

#include <fstream>
#include <iostream>


void cmd_compile(const std::string& path) {
    auto r = assemble(read_file(path));
    std::string out_path = path.substr(0, path.rfind('.')) + "_native.cpp";
    std::ofstream out(out_path);

    out << "#include <iostream>\n#include <fstream>\n#include <string>\n#include <cstdint>\n\n";
    out << "uint16_t R[8] = {0};\n";
    out << "uint8_t mem[65536] = {0};\n";
    out << "uint16_t sp = 0xFFFF;\n";
    out << "bool zf = false, cf = false;\n";
    out << "void push16(uint16_t v) { sp -= 2; mem[sp] = v & 0xFF; mem[sp + 1] = (v >> 8) & 0xFF; }\n";
    out << "uint16_t pop16() { uint16_t v = mem[sp] | (mem[sp + 1] << 8); sp += 2; return v; }\n\n";
    out << "int main() {\n";
    out << "    uint32_t steps = 0;\n";

    for (size_t i = 0; i < r.data.size(); i++) {
        out << "    mem[" << (r.code.size() + i) << "] = " << (int)r.data[i] << ";\n";
    }

    out << "    uint16_t pc = 0;\n";
    out << "    while (true) {\n";
    out << "        if (++steps > 100000) { std::cout << \"Max steps reached\\n\"; break; }\n";
    out << "        switch (pc) {\n";

    size_t i = 0;
    while (i < r.code.size()) {
        out << "            case " << i << ": // ";
        uint8_t op = r.code[i];

        if (op == 0x00) { out << "HALT\n                return 0;\n"; i += 1; }
        else if (op == 0x01) { out << "RET\n                pc = pop16(); break;\n"; i += 1; }
        else if (op == 0x02) { out << "NOP\n                pc += 1; break;\n"; i += 1; }
        else if (op == 0x10 || op == 0x11 || op == 0x12 || op == 0x13 ||
                 op == 0x14 || op == 0x15 || op == 0x16 || op == 0x17) {
            uint16_t addr = r.code[i+1] | (r.code[i+2] << 8);
            std::string name = (op==0x10)?"JMP":(op==0x11)?"JZ":(op==0x12)?"JNZ":(op==0x13)?"CALL":
                               (op==0x14)?"JLT":(op==0x15)?"JGT":(op==0x16)?"JLE":"JGE";
            out << name << " 0x" << std::hex << addr << std::dec << "\n";
            if (op == 0x10) out << "                pc = " << addr << "; break;\n";
            else if (op == 0x11) out << "                if (zf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x12) out << "                if (!zf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x13) out << "                push16(pc + 3); pc = " << addr << "; break;\n";
            else if (op == 0x14) out << "                if (cf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x15) out << "                if (!cf && !zf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x16) out << "                if (cf || zf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x17) out << "                if (!cf) pc = " << addr << "; else pc += 3; break;\n";
            i += 3;
        }
        else if (op == 0x21) {
            uint8_t rd = r.code[i+1] & 7;
            uint16_t imm = r.code[i+2] | (r.code[i+3] << 8);
            out << "MOVI R" << (int)rd << ", " << imm << "\n                R[" << (int)rd << "] = " << imm << "; pc += 4; break;\n";
            i += 4;
        }
        else if (op == 0x20 || op == 0x22 || op == 0x23 || op == 0x24 || op == 0x25 ||
                 op == 0x30 || op == 0x31 || op == 0x32 || op == 0x33 || op == 0x34 ||
                 op == 0x40 || op == 0x41 || op == 0x42 || op == 0x43 || op == 0x44) {
            uint8_t rd = (r.code[i+1] >> 3) & 7, rs = r.code[i+1] & 7;
            std::string name = "UNKNOWN";
            if(op==0x20)name="MOV"; else if(op==0x22)name="LOAD"; else if(op==0x23)name="LOADW";
            else if(op==0x24)name="STORE"; else if(op==0x25)name="STOREW";
            else if(op==0x30)name="ADD"; else if(op==0x31)name="SUB"; else if(op==0x32)name="MUL";
            else if(op==0x33)name="DIV"; else if(op==0x34)name="CMP";
            else if(op==0x40)name="AND"; else if(op==0x41)name="OR"; else if(op==0x42)name="XOR";
            else if(op==0x43)name="SHL"; else if(op==0x44)name="SHR";

            out << name << " R" << (int)rd << ", R" << (int)rs << "\n";
            if (op == 0x20) out << "                R[" << (int)rd << "] = R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x22) out << "                R[" << (int)rd << "] = mem[R[" << (int)rs << "]]; zf = (R[" << (int)rd << "] == 0); pc += 2; break;\n";
            else if (op == 0x23) out << "                R[" << (int)rd << "] = mem[R[" << (int)rs << "]] | (mem[R[" << (int)rs << "] + 1] << 8); pc += 2; break;\n";
            else if (op == 0x24) out << "                mem[R[" << (int)rs << "]] = R[" << (int)rd << "] & 0xFF; pc += 2; break;\n";
            else if (op == 0x25) out << "                mem[R[" << (int)rs << "]] = R[" << (int)rd << "] & 0xFF; mem[R[" << (int)rs << "] + 1] = (R[" << (int)rd << "] >> 8) & 0xFF; pc += 2; break;\n";
            else if (op == 0x30) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] + R[" << (int)rs << "]) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x31) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] - R[" << (int)rs << "]) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x32) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] * R[" << (int)rs << "]) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x33) out << "                if (R[" << (int)rs << "] != 0) R[" << (int)rd << "] /= R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x34) out << "                zf = (R[" << (int)rd << "] == R[" << (int)rs << "]); cf = (R[" << (int)rd << "] < R[" << (int)rs << "]); pc += 2; break;\n";
            else if (op == 0x40) out << "                R[" << (int)rd << "] &= R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x41) out << "                R[" << (int)rd << "] |= R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x42) out << "                R[" << (int)rd << "] ^= R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x43) out << "                R[" << (int)rd << "] <<= (R[" << (int)rs << "] & 0x0F); pc += 2; break;\n";
            else if (op == 0x44) out << "                R[" << (int)rd << "] >>= (R[" << (int)rs << "] & 0x0F); pc += 2; break;\n";
            i += 2;
        }
        else if (op == 0x28 || op == 0x29 || op == 0x35 || op == 0x36 ||
                 op == 0x50 || op == 0x51 || op == 0x52) {
            uint8_t rd = r.code[i+1] & 7;
            std::string name = "UNKNOWN";
            if(op==0x28)name="PUSH"; else if(op==0x29)name="POP"; else if(op==0x35)name="INC";
            else if(op==0x36)name="DEC"; else if(op==0x50)name="PRINT"; else if(op==0x51)name="PRINTCH";
            else if(op==0x52)name="READCH";

            out << name << " R" << (int)rd << "\n";
            if (op == 0x28) out << "                push16(R[" << (int)rd << "]); pc += 2; break;\n";
            else if (op == 0x29) out << "                R[" << (int)rd << "] = pop16(); pc += 2; break;\n";
            else if (op == 0x35) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] + 1) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x36) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] - 1) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x50) out << "                std::cout << \"PRINT: R" << (int)rd << " = \" << R[" << (int)rd << "] << \"\\n\"; pc += 2; break;\n";
            else if (op == 0x51) out << "                std::cout << (char)R[" << (int)rd << "] << std::flush; pc += 2; break;\n";
            else if (op == 0x52) out << "                R[" << (int)rd << "] = std::cin.get(); zf = (R[" << (int)rd << "] == 0); pc += 2; break;\n";
            i += 2;
        }
        else if (op == 0x60) {
            out << "SYSCALL\n";
            out << "                if (R[0] == 1) { std::string fn; for(int j=0; mem[R[1]+j]; j++) fn += (char)mem[R[1]+j]; std::ifstream f(fn, std::ios::binary); if(f){ f.seekg(0,std::ios::end); int sz = f.tellg(); f.seekg(0,std::ios::beg); f.read((char*)&mem[R[2]], sz); R[4]=sz; } else R[4]=0xFFFF; }\n";
            out << "                else if (R[0] == 2) { std::string fn; for(int j=0; mem[R[1]+j]; j++) fn += (char)mem[R[1]+j]; std::ofstream f(fn, std::ios::binary); if(f){ f.write((char*)&mem[R[2]], R[3]); R[4]=R[3]; } else R[4]=0xFFFF; }\n";
            out << "                else R[4] = 0xFFFF;\n";
            out << "                pc += 1; break;\n"; i += 1;
        }
        else { out << "UNKNOWN\n                pc += 1; break;\n"; i += 1; }
    }

    out << "            default: return 0;\n";
    out << "        }\n";
    out << "    }\n";
    out << "    return 0;\n";
    out << "}\n";
    out.close();
    std::cout << "Generated native C++: " << out_path << "\n";
    std::cout << "To compile native EXE, run:\n";
    std::cout << "g++ -O3 " << out_path << " -o " << path.substr(0, path.rfind('.')) << "_native.exe\n";
}
