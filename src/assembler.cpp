#include "breeze/breeze.h"
#include <cctype>
#include <sstream>
#include <stdexcept>
#include <iomanip>

const std::unordered_map<uint8_t, char>& get_charset() {
	static std::unordered_map<uint8_t, char> t = []() {
		std::unordered_map<uint8_t, char> m;
		for (int i = 0; i < 128; i++) m[(uint8_t)i] = (char)i;
		return m;
	}();
	return t;
}

const std::unordered_map<char, uint8_t>& get_rev_charset() {
	static std::unordered_map<char, uint8_t> t = []() {
		std::unordered_map<char, uint8_t> m;
		for (int i = 0; i < 128; i++) m[(char)i] = (uint8_t)i;
		return m;
	}();
	return t;
}

static std::string trim(const std::string& s) {
	size_t a = s.find_first_not_of(" \t\r\n");
	if (a == std::string::npos) return "";
	size_t b = s.find_last_not_of(" \t\r\n");
	return s.substr(a, b - a + 1);
}

static std::string upper(std::string s) {
	for (auto& c : s) c = (char)std::toupper((unsigned char)c);
	return s;
}

static std::string strip_comment(const std::string& line) {
	std::string r = line;
	auto p = r.find(';');
	if (p != std::string::npos) r = r.substr(0, p);
	p = r.find("//");
	if (p != std::string::npos) r = r.substr(0, p);
	while (!r.empty() && std::isspace((unsigned char)r.back())) r.pop_back();
	return r;
}

static std::vector<std::string> split_data(const std::string& s) {
	std::vector<std::string> out;
	std::string buf;
	bool q = false;
	for (char c : s) {
		if (c == '"') { q = !q; buf += c; }
		else if (c == ',' && !q) { out.push_back(trim(buf)); buf.clear(); }
		else buf += c;
	}
	if (!buf.empty()) out.push_back(trim(buf));
	return out;
}

static uint16_t parse_num(const std::string& s) {
	std::string t = trim(s);
	if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X'))
		return (uint16_t)std::stoul(t, nullptr, 16);
	return (uint16_t)std::stoul(t, nullptr, 10);
}

static uint8_t parse_reg(const std::string& s) {
	std::string t = upper(trim(s));
	if (t.size() != 2 || t[0] != 'R' || t[1] < '0' || t[1] > '7')
		throw std::runtime_error("Invalid register (R0-R7): " + s);
	return t[1] - '0';
}

static const char* PRINTSTR_SUB = R"(
__printstr:
PUSH R0
PUSH R1
__printstr_loop:
LOAD R1, R0
JZ __printstr_done
PRINTCH R1
INC R0
JMP __printstr_loop
__printstr_done:
POP R1
POP R0
RET
)";

struct Parsed {
	std::string label;
	std::string mn;
	std::vector<std::string> ops;
	bool valid = false;
};

static Parsed parse_line(const std::string& line) {
	Parsed p;
	std::string s = trim(strip_comment(line));
	if (s.empty()) return p;
	p.valid = true;
	auto colon = s.find(':');
	if (colon != std::string::npos) {
		p.label = trim(s.substr(0, colon));
		s = trim(s.substr(colon + 1));
	}
	if (s.empty()) return p;
	std::stringstream ss(s);
	ss >> p.mn;
	p.mn = upper(p.mn);
	std::string rest;
	std::getline(ss, rest);
	rest = trim(rest);
	if (p.mn == "DB" || p.mn == "DBRAW") {
		if (!rest.empty()) p.ops.push_back(rest);
	} else {
		std::stringstream os(rest);
		std::string item;
		while (std::getline(os, item, ',')) p.ops.push_back(trim(item));
	}
	return p;
}

static std::string expand_pseudo(const std::string& source) {
	std::stringstream in(source);
	std::ostringstream out;
	std::string line;
	std::vector<std::pair<std::string, std::string>> strs;
	bool used = false;
	int idx = 0;
	while (std::getline(in, line)) {
		std::string clean = trim(strip_comment(line));
		if (clean.empty()) { out << line << "\n"; continue; }
		std::string label, rest = clean;
		auto colon = clean.find(':');
		if (colon != std::string::npos) {
			label = trim(clean.substr(0, colon));
			rest = trim(clean.substr(colon + 1));
		}
		std::string up = upper(rest);
		if (up.rfind("PRINTSTR", 0) == 0) {
			auto q1 = rest.find('"');
			auto q2 = rest.rfind('"');
			if (q1 == std::string::npos || q2 == std::string::npos || q2 <= q1)
				throw std::runtime_error("PRINTSTR syntax error: " + line);
			std::string s = rest.substr(q1 + 1, q2 - q1 - 1);
			std::string tag = "__str_" + std::to_string(idx++);
			strs.push_back({tag, s});
			used = true;
			if (!label.empty()) out << label << ": ";
			out << "MOVI R0, " << tag << "\n";
			out << "    CALL __printstr\n";
		} else {
			out << line << "\n";
		}
	}
	if (used) {
		out << PRINTSTR_SUB;
		for (auto& kv : strs) out << kv.first << ": DB \"" << kv.second << "\"\n";
	}
	return out.str();
}

AssembleResult assemble(const std::string& source) {
	std::string expanded = expand_pseudo(source);
	std::stringstream ss(expanded);
	std::string line;
	
	struct Item { std::string label, mn; std::vector<std::string> ops; bool has_mn; };
	std::vector<Item> code_items, data_items;
	
	while (std::getline(ss, line)) {
		Parsed p = parse_line(line);
		if (!p.valid) continue;
		bool has_mn = !p.mn.empty();
		Item it{p.label, p.mn, p.ops, has_mn};
		if (p.mn == "DB" || p.mn == "DBRAW") data_items.push_back(it);
		else code_items.push_back(it);
	}
	
	AssembleResult result;
	uint16_t addr = 0;
	
	// 第一遍：计算指令长度并生成符号表
	for (auto& it : code_items) {
		if (!it.label.empty()) {
			if (result.symbols.count(it.label)) throw std::runtime_error("Duplicate label: " + it.label);
			result.symbols[it.label] = addr;
		}
		if (!it.has_mn) continue;
		std::string& mn = it.mn;
		
		int len = 2; // 默认 2 字节 (MOV, ADD, PRINT, PUSH 等)
		if (mn == "HALT" || mn == "RET" || mn == "NOP" || mn == "SYSCALL") len = 1;
		else if (mn == "MOVI") len = 4;
		else if (mn == "JMP" || mn == "JZ" || mn == "JNZ" || mn == "CALL" ||
                 mn == "JLT" || mn == "JGT" || mn == "JLE" || mn == "JGE") len = 3;
		addr += len;
	}
	
	uint16_t data_base = addr;
	
	for (auto& it : data_items) {
		if (!it.label.empty()) {
			if (result.symbols.count(it.label)) throw std::runtime_error("Duplicate label: " + it.label);
			result.symbols[it.label] = data_base + (uint16_t)result.data.size();
		}
		std::string raw = it.ops.empty() ? "" : it.ops[0];
		for (auto& item : split_data(raw)) {
			if (item.size() >= 2 && item.front() == '"' && item.back() == '"') {
				std::string s = item.substr(1, item.size() - 2);
				auto& rev = get_rev_charset();
				for (char c : s) {
					auto f = rev.find(c);
					if (f == rev.end()) throw std::runtime_error(std::string("Char not in charset: ") + c);
					result.data.push_back(f->second);
				}
				if (it.mn == "DB") result.data.push_back(0);
			} else {
				result.data.push_back((uint8_t)(parse_num(item) & 0xFF));
			}
		}
	}
	
	auto sym = [&](const std::string& s) -> uint16_t {
		auto f = result.symbols.find(s);
		return f != result.symbols.end() ? f->second : parse_num(s);
	};
	
	// 第二遍：生成机器码
	for (auto& it : code_items) {
		if (!it.has_mn) continue;
		std::string& mn = it.mn;
		std::vector<std::string>& o = it.ops;
		auto append16 = [&](uint16_t v) {
			result.code.push_back(v & 0xFF);
			result.code.push_back((v >> 8) & 0xFF);
		};
		auto regs = [&]() {
			return (uint8_t)((parse_reg(o[0]) << 3) | parse_reg(o[1]));
		};
		
		if (mn == "HALT") result.code.push_back(0x00);
		else if (mn == "RET") result.code.push_back(0x01);
		else if (mn == "NOP") result.code.push_back(0x02);
		else if (mn == "SYSCALL") result.code.push_back(0x60);
		else if (mn == "JMP") { result.code.push_back(0x10); append16(sym(o[0])); }
		else if (mn == "JZ")  { result.code.push_back(0x11); append16(sym(o[0])); }
		else if (mn == "JNZ") { result.code.push_back(0x12); append16(sym(o[0])); }
		else if (mn == "CALL"){ result.code.push_back(0x13); append16(sym(o[0])); }
		// --- 新增的比较跳转指令 ---
		else if (mn == "JLT") { result.code.push_back(0x14); append16(sym(o[0])); }
		else if (mn == "JGT") { result.code.push_back(0x15); append16(sym(o[0])); }
		else if (mn == "JLE") { result.code.push_back(0x16); append16(sym(o[0])); }
		else if (mn == "JGE") { result.code.push_back(0x17); append16(sym(o[0])); }
		// --------------------------
		
		else if (mn == "MOV")   { result.code.push_back(0x20); result.code.push_back(regs()); }
		else if (mn == "MOVI")  { result.code.push_back(0x21); result.code.push_back(parse_reg(o[0])); append16(sym(o[1])); }
		else if (mn == "LOAD")  { result.code.push_back(0x22); result.code.push_back(regs()); }
		else if (mn == "LOADW") { result.code.push_back(0x23); result.code.push_back(regs()); }
		else if (mn == "STORE") { result.code.push_back(0x24); result.code.push_back(regs()); }
		else if (mn == "STOREW"){ result.code.push_back(0x25); result.code.push_back(regs()); }
		
		else if (mn == "PUSH") { result.code.push_back(0x28); result.code.push_back(parse_reg(o[0])); }
		else if (mn == "POP")  { result.code.push_back(0x29); result.code.push_back(parse_reg(o[0])); }
		
		else if (mn == "ADD") { result.code.push_back(0x30); result.code.push_back(regs()); }
		else if (mn == "SUB") { result.code.push_back(0x31); result.code.push_back(regs()); }
		else if (mn == "MUL") { result.code.push_back(0x32); result.code.push_back(regs()); }
		else if (mn == "DIV") { result.code.push_back(0x33); result.code.push_back(regs()); }
		else if (mn == "CMP") { result.code.push_back(0x34); result.code.push_back(regs()); }
		else if (mn == "INC") { result.code.push_back(0x35); result.code.push_back(parse_reg(o[0])); }
		else if (mn == "DEC") { result.code.push_back(0x36); result.code.push_back(parse_reg(o[0])); }
		
		else if (mn == "AND") { result.code.push_back(0x40); result.code.push_back(regs()); }
		else if (mn == "OR")  { result.code.push_back(0x41); result.code.push_back(regs()); }
		else if (mn == "XOR") { result.code.push_back(0x42); result.code.push_back(regs()); }
		else if (mn == "SHL") { result.code.push_back(0x43); result.code.push_back(regs()); }
		else if (mn == "SHR") { result.code.push_back(0x44); result.code.push_back(regs()); }
		
		else if (mn == "PRINT")   { result.code.push_back(0x50); result.code.push_back(parse_reg(o[0])); }
		else if (mn == "PRINTCH") { result.code.push_back(0x51); result.code.push_back(parse_reg(o[0])); }
		else if (mn == "READCH")  { result.code.push_back(0x52); result.code.push_back(parse_reg(o[0])); }
		
		else throw std::runtime_error("Unhandled instruction: " + mn);
	}
	return result;
}


std::string disassemble(const std::vector<uint8_t>& code) {
	std::ostringstream out;
	char buf[64];
	for (size_t i = 0; i < code.size(); ) {
		uint16_t pc = (uint16_t)i;
		uint8_t op = code[i];
		snprintf(buf, sizeof(buf), "%04X: ", pc); out << buf;
		
		if (op == 0x00) { out << "HALT\n"; i += 1; }
		else if (op == 0x01) { out << "RET\n"; i += 1; }
		else if (op == 0x02) { out << "NOP\n"; i += 1; }
		else if (op >= 0x10 && op <= 0x13) {
			uint16_t addr = code[i+1] | (code[i+2] << 8);
			std::string n = (op==0x10)?"JMP":(op==0x11)?"JZ":(op==0x12)?"JNZ":"CALL";
			snprintf(buf, sizeof(buf), "%s 0x%04X\n", n.c_str(), addr); out << buf;
			i += 3;
		}
		else if (op == 0x21) {
			uint16_t imm = code[i+2] | (code[i+3] << 8);
			snprintf(buf, sizeof(buf), "MOVI R%d, 0x%04X\n", code[i+1], imm); out << buf;
			i += 4;
		}
		else if (op >= 0x20 && op <= 0x36) {
			std::string n = "UNKNOWN";
			if(op==0x20)n="MOV"; else if(op==0x22)n="LOAD"; else if(op==0x23)n="LOADW";
			else if(op==0x24)n="STORE"; else if(op==0x25)n="STOREW";
			else if(op==0x30)n="ADD"; else if(op==0x31)n="SUB"; else if(op==0x32)n="MUL";
			else if(op==0x33)n="DIV"; else if(op==0x34)n="CMP";
			
			if (op == 0x28 || op == 0x29 || op == 0x35 || op == 0x36) {
				snprintf(buf, sizeof(buf), "%s R%d\n", n.c_str(), code[i+1]); out << buf;
			} else {
				snprintf(buf, sizeof(buf), "%s R%d, R%d\n", n.c_str(), (code[i+1]>>3)&7, code[i+1]&7); out << buf;
			}
			i += 2;
		}
		else if (op >= 0x40 && op <= 0x52) {
			std::string n = "IO";
			if(op==0x40)n="AND"; else if(op==0x41)n="OR"; else if(op==0x42)n="XOR";
			else if(op==0x43)n="SHL"; else if(op==0x44)n="SHR";
			else if(op==0x50)n="PRINT"; else if(op==0x51)n="PRINTCH"; else if(op==0x52)n="READCH";
			
			if (op >= 0x40 && op <= 0x44) {
				snprintf(buf, sizeof(buf), "%s R%d, R%d\n", n.c_str(), (code[i+1]>>3)&7, code[i+1]&7); out << buf;
			} else {
				snprintf(buf, sizeof(buf), "%s R%d\n", n.c_str(), code[i+1]); out << buf;
			}
			i += 2;
		}
		else {
			snprintf(buf, sizeof(buf), "DB 0x%02X\n", op); out << buf;
			i += 1;
		}
	}
	return out.str();
}
