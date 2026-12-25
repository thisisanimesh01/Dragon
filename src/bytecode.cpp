#include "bytecode.h"

#include <cstring>
#include <iomanip>
#include <sstream>

namespace dragon {

namespace {

constexpr uint8_t DRNC_MAGIC[4] = {'D', 'R', 'N', 'C'};
constexpr uint16_t DRNC_VERSION = 2;

enum class ConstTag : uint8_t {
    TAG_NULL = 0,
    TAG_INT = 1,
    TAG_FLOAT = 2,
    TAG_BOOL = 3,
    TAG_STRING = 4
};

uint64_t fnv1a64(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

void writeU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void writeU32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
    }
}

void writeU64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
    }
}

void writeStr(std::vector<uint8_t>& out, const std::string& s) {
    writeU32(out, static_cast<uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

class BinaryReader {
public:
    BinaryReader(const std::vector<uint8_t>& data, const std::string& filename)
        : data_(data), filename_(filename) {}

    uint8_t readU8() {
        ensure(1);
        return data_[pos_++];
    }

    uint16_t readU16() {
        ensure(2);
        uint16_t v = static_cast<uint16_t>(data_[pos_]) |
                     (static_cast<uint16_t>(data_[pos_ + 1]) << 8);
        pos_ += 2;
        return v;
    }

    uint32_t readU32() {
        ensure(4);
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            v |= static_cast<uint32_t>(data_[pos_ + i]) << (i * 8);
        }
        pos_ += 4;
        return v;
    }

    uint64_t readU64() {
        ensure(8);
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) {
            v |= static_cast<uint64_t>(data_[pos_ + i]) << (i * 8);
        }
        pos_ += 8;
        return v;
    }

    std::string readStr() {
        uint32_t len = readU32();
        ensure(len);
        std::string s(reinterpret_cast<const char*>(&data_[pos_]), len);
        pos_ += len;
        return s;
    }

    size_t pos() const { return pos_; }
    size_t remaining() const { return data_.size() - pos_; }

private:
    const std::vector<uint8_t>& data_;
    std::string filename_;
    size_t pos_ = 0;

    void ensure(size_t n) const {
        if (pos_ + n > data_.size()) {
            throw DragonError(ErrorCategory::Runtime, SourceSpan{filename_, 1, 1, 0, 0},
                              "Malformed or truncated .drnc bytecode file");
        }
    }
};

uint16_t readCodeU16(const Chunk& chunk, size_t offset) {
    return static_cast<uint16_t>(chunk.code[offset]) |
           (static_cast<uint16_t>(chunk.code[offset + 1]) << 8);
}

} // namespace

void Chunk::write(uint8_t byte, const SourceSpan& span) {
    code.push_back(byte);
    spans.push_back(span);
}

void Chunk::writeUint16(uint16_t val, const SourceSpan& span) {
    write(static_cast<uint8_t>(val & 0xFF), span);
    write(static_cast<uint8_t>((val >> 8) & 0xFF), span);
}

uint16_t Chunk::addConstant(const Value& val) {
    for (size_t i = 0; i < constants.size(); ++i) {
        if (constants[i].isInt() && val.isInt() && constants[i].asInt() == val.asInt()) {
            return static_cast<uint16_t>(i);
        }
        if (constants[i].isFloat() && val.isFloat() && constants[i].asFloat() == val.asFloat()) {
            return static_cast<uint16_t>(i);
        }
        if (constants[i].isString() && val.isString() && constants[i].asString() == val.asString()) {
            return static_cast<uint16_t>(i);
        }
        if (constants[i].isBool() && val.isBool() && constants[i].asBool() == val.asBool()) {
            return static_cast<uint16_t>(i);
        }
        if (constants[i].isNull() && val.isNull()) {
            return static_cast<uint16_t>(i);
        }
    }
    constants.push_back(val);
    return static_cast<uint16_t>(constants.size() - 1);
}

std::string disassembleModule(const BytecodeModule& mod) {
    std::ostringstream out;
    for (size_t p = 0; p < mod.protos.size(); ++p) {
        const auto& proto = mod.protos[p];
        out << "== fn#" << p << " " << proto.name
            << " (arity=" << proto.minArity << ".." << proto.maxArity
            << ", upvalues=" << proto.upvalueCount << ") ==\n";
        const auto& chunk = proto.chunk;
        for (size_t i = 0; i < chunk.code.size();) {
            out << std::setw(4) << std::setfill('0') << i << " ";
            if (i < chunk.spans.size()) {
                out << "L" << std::setw(3) << std::setfill(' ') << chunk.spans[i].line << " ";
            }
            OpCode op = static_cast<OpCode>(chunk.code[i++]);
            auto constInst = [&](const char* name) {
                uint16_t idx = readCodeU16(chunk, i);
                i += 2;
                out << name << " #" << idx;
                if (idx < chunk.constants.size()) {
                    out << " (" << chunk.constants[idx].toString() << ")";
                }
                out << "\n";
            };
            auto u16Inst = [&](const char* name) {
                uint16_t val = readCodeU16(chunk, i);
                i += 2;
                out << name << " " << val << "\n";
            };
            switch (op) {
                case OpCode::OP_CONSTANT: constInst("OP_CONSTANT"); break;
                case OpCode::OP_NULL: out << "OP_NULL\n"; break;
                case OpCode::OP_TRUE: out << "OP_TRUE\n"; break;
                case OpCode::OP_FALSE: out << "OP_FALSE\n"; break;
                case OpCode::OP_POP: out << "OP_POP\n"; break;
                case OpCode::OP_DUP: out << "OP_DUP\n"; break;
                case OpCode::OP_DEFINE_GLOBAL: {
                    uint16_t idx = readCodeU16(chunk, i);
                    uint8_t isC = chunk.code[i + 2];
                    i += 3;
                    out << "OP_DEFINE_GLOBAL #" << idx << " const=" << (int)isC << "\n";
                    break;
                }
                case OpCode::OP_GET_GLOBAL: constInst("OP_GET_GLOBAL"); break;
                case OpCode::OP_SET_GLOBAL: constInst("OP_SET_GLOBAL"); break;
                case OpCode::OP_GET_LOCAL: u16Inst("OP_GET_LOCAL"); break;
                case OpCode::OP_SET_LOCAL: u16Inst("OP_SET_LOCAL"); break;
                case OpCode::OP_GET_UPVALUE: u16Inst("OP_GET_UPVALUE"); break;
                case OpCode::OP_SET_UPVALUE: u16Inst("OP_SET_UPVALUE"); break;
                case OpCode::OP_CLOSE_UPVALUE: out << "OP_CLOSE_UPVALUE\n"; break;
                case OpCode::OP_ADD: out << "OP_ADD\n"; break;
                case OpCode::OP_SUB: out << "OP_SUB\n"; break;
                case OpCode::OP_MUL: out << "OP_MUL\n"; break;
                case OpCode::OP_DIV: out << "OP_DIV\n"; break;
                case OpCode::OP_MOD: out << "OP_MOD\n"; break;
                case OpCode::OP_NEG: out << "OP_NEG\n"; break;
                case OpCode::OP_POS: out << "OP_POS\n"; break;
                case OpCode::OP_NOT: out << "OP_NOT\n"; break;
                case OpCode::OP_EQ: out << "OP_EQ\n"; break;
                case OpCode::OP_NEQ: out << "OP_NEQ\n"; break;
                case OpCode::OP_LT: out << "OP_LT\n"; break;
                case OpCode::OP_LE: out << "OP_LE\n"; break;
                case OpCode::OP_GT: out << "OP_GT\n"; break;
                case OpCode::OP_GE: out << "OP_GE\n"; break;
                case OpCode::OP_IN: out << "OP_IN\n"; break;
                case OpCode::OP_JUMP: u16Inst("OP_JUMP"); break;
                case OpCode::OP_JUMP_IF_FALSE: u16Inst("OP_JUMP_IF_FALSE"); break;
                case OpCode::OP_JUMP_IF_FALSE_KEEP: u16Inst("OP_JUMP_IF_FALSE_KEEP"); break;
                case OpCode::OP_JUMP_IF_TRUE_KEEP: u16Inst("OP_JUMP_IF_TRUE_KEEP"); break;
                case OpCode::OP_LOOP: u16Inst("OP_LOOP"); break;
                case OpCode::OP_CLOSURE: {
                    uint16_t pidx = readCodeU16(chunk, i);
                    i += 2;
                    out << "OP_CLOSURE fn#" << pidx << "\n";
                    if (pidx < mod.protos.size()) {
                        i += mod.protos[pidx].upvalueCount * 3;
                    }
                    break;
                }
                case OpCode::OP_CALL: {
                    uint8_t argc = chunk.code[i++];
                    out << "OP_CALL " << (int)argc << "\n";
                    break;
                }
                case OpCode::OP_RETURN: out << "OP_RETURN\n"; break;
                case OpCode::OP_BUILD_LIST: u16Inst("OP_BUILD_LIST"); break;
                case OpCode::OP_BUILD_MAP: u16Inst("OP_BUILD_MAP"); break;
                case OpCode::OP_GET_INDEX: out << "OP_GET_INDEX\n"; break;
                case OpCode::OP_SET_INDEX: out << "OP_SET_INDEX\n"; break;
                case OpCode::OP_SLICE: {
                    uint8_t flags = chunk.code[i++];
                    out << "OP_SLICE flags=" << (int)flags << "\n";
                    break;
                }
                case OpCode::OP_GET_MEMBER: constInst("OP_GET_MEMBER"); break;
                case OpCode::OP_SET_MEMBER: constInst("OP_SET_MEMBER"); break;
                case OpCode::OP_STRUCT: u16Inst("OP_STRUCT"); break;
                case OpCode::OP_PUSH_TRY: {
                    uint16_t c = readCodeU16(chunk, i);
                    uint16_t f = readCodeU16(chunk, i + 2);
                    i += 4;
                    out << "OP_PUSH_TRY catch=" << c << " finally=" << f << "\n";
                    break;
                }
                case OpCode::OP_POP_TRY: out << "OP_POP_TRY\n"; break;
                case OpCode::OP_THROW: out << "OP_THROW\n"; break;
                case OpCode::OP_END_FINALLY: out << "OP_END_FINALLY\n"; break;
                case OpCode::OP_SAY: out << "OP_SAY\n"; break;
                case OpCode::OP_INTERP: u16Inst("OP_INTERP"); break;
                case OpCode::OP_IMPORT: {
                    uint16_t pIdx = readCodeU16(chunk, i);
                    uint16_t aIdx = readCodeU16(chunk, i + 2);
                    i += 4;
                    out << "OP_IMPORT #" << pIdx << " as #" << aIdx << "\n";
                    break;
                }
                case OpCode::OP_EXPORT: constInst("OP_EXPORT"); break;
            }
        }
    }
    return out.str();
}

std::vector<uint8_t> serializeBytecode(const BytecodeModule& mod) {
    std::vector<uint8_t> out;
    out.insert(out.end(), DRNC_MAGIC, DRNC_MAGIC + 4);
    writeU16(out, DRNC_VERSION);

    writeU32(out, static_cast<uint32_t>(mod.structs.size()));
    for (const auto& st : mod.structs) {
        writeStr(out, st.name);
        writeU16(out, static_cast<uint16_t>(st.fields.size()));
        for (const auto& f : st.fields) writeStr(out, f);
        writeU16(out, static_cast<uint16_t>(st.methods.size()));
        for (const auto& m : st.methods) {
            writeStr(out, m.first);
            writeU16(out, m.second);
        }
    }

    writeU32(out, static_cast<uint32_t>(mod.protos.size()));
    for (const auto& proto : mod.protos) {
        writeStr(out, proto.name);
        writeU16(out, proto.minArity);
        writeU16(out, proto.maxArity);
        out.push_back(proto.hasVariadic ? 1 : 0);
        writeU16(out, proto.upvalueCount);
        for (const auto& uv : proto.upvalues) {
            out.push_back(uv.isLocal ? 1 : 0);
            writeU16(out, uv.index);
        }
        writeU16(out, static_cast<uint16_t>(proto.defaultProtos.size()));
        for (uint16_t dp : proto.defaultProtos) writeU16(out, dp);

        writeU32(out, static_cast<uint32_t>(proto.chunk.constants.size()));
        for (const auto& c : proto.chunk.constants) {
            if (c.isNull()) {
                out.push_back(static_cast<uint8_t>(ConstTag::TAG_NULL));
            } else if (c.isInt()) {
                out.push_back(static_cast<uint8_t>(ConstTag::TAG_INT));
                writeU64(out, static_cast<uint64_t>(c.asInt()));
            } else if (c.isFloat()) {
                out.push_back(static_cast<uint8_t>(ConstTag::TAG_FLOAT));
                uint64_t bits = 0;
                double d = c.asFloat();
                std::memcpy(&bits, &d, sizeof(bits));
                writeU64(out, bits);
            } else if (c.isBool()) {
                out.push_back(static_cast<uint8_t>(ConstTag::TAG_BOOL));
                out.push_back(c.asBool() ? 1 : 0);
            } else if (c.isString()) {
                out.push_back(static_cast<uint8_t>(ConstTag::TAG_STRING));
                writeStr(out, c.asString());
            } else {
                out.push_back(static_cast<uint8_t>(ConstTag::TAG_NULL));
            }
        }

        writeU32(out, static_cast<uint32_t>(proto.chunk.code.size()));
        out.insert(out.end(), proto.chunk.code.begin(), proto.chunk.code.end());
        for (size_t i = 0; i < proto.chunk.code.size(); ++i) {
            uint32_t line = i < proto.chunk.spans.size() ? static_cast<uint32_t>(proto.chunk.spans[i].line) : 1;
            writeU32(out, line);
        }
    }

    uint64_t hash = fnv1a64(out.data(), out.size());
    writeU64(out, hash);
    return out;
}

void verifyBytecodeModule(const BytecodeModule& mod, const std::string& filename) {
    auto fail = [&](size_t line, const std::string& msg) -> void {
        throw DragonError(ErrorCategory::Runtime, SourceSpan{filename, line, 1, 0, 0},
                          "Bytecode verification failed: " + msg);
    };

    if (mod.protos.empty() || mod.protos.size() > 65535) {
        fail(1, "Invalid function prototype count");
    }
    if (mod.structs.size() > 65535) {
        fail(1, "Invalid struct prototype count");
    }
    for (const auto& st : mod.structs) {
        for (const auto& m : st.methods) {
            if (m.second >= mod.protos.size()) {
                fail(1, "Struct method prototype index out of bounds");
            }
        }
    }

    for (size_t pIdx = 0; pIdx < mod.protos.size(); ++pIdx) {
        const auto& proto = mod.protos[pIdx];
        if (proto.chunk.code.size() > 16ULL * 1024ULL * 1024ULL) {
            fail(1, "Function bytecode exceeds 16 MiB limit");
        }
        if (proto.chunk.constants.size() > 65535) {
            fail(1, "Constant pool exceeds 65535 entries");
        }
        for (uint16_t dp : proto.defaultProtos) {
            if (dp != 0xFFFF) {
                if (dp >= mod.protos.size()) {
                    fail(1, "Default parameter prototype index out of bounds");
                }
                if (mod.protos[dp].upvalueCount > proto.upvalueCount) {
                    fail(1, "Default parameter thunk upvalue count exceeds enclosing function");
                }
            }
        }
        if (proto.hasVariadic && proto.defaultProtos.empty()) {
            fail(1, "Variadic prototype missing parameter metadata");
        }
        if (proto.upvalues.size() != proto.upvalueCount) {
            fail(1, "Upvalue count mismatch in prototype");
        }
        for (const auto& uv : proto.upvalues) {
            if (!uv.isLocal && pIdx == 0) {
                fail(1, "Main prototype cannot capture non-local upvalues");
            }
        }

        const auto& code = proto.chunk.code;
        const auto& consts = proto.chunk.constants;
        std::vector<bool> isBoundary(code.size(), false);
        std::vector<size_t> jumpTargets;

        auto needConstStr = [&](uint16_t idx, size_t line) {
            if (idx >= consts.size()) fail(line, "Constant index out of bounds");
            if (!consts[idx].isString()) fail(line, "Expected string constant");
        };

        for (size_t ip = 0; ip < code.size();) {
            isBoundary[ip] = true;
            size_t line = ip < proto.chunk.spans.size() ? proto.chunk.spans[ip].line : 1;
            uint8_t rawOp = code[ip++];
            if (rawOp > static_cast<uint8_t>(OpCode::OP_EXPORT)) {
                fail(line, "Invalid opcode " + std::to_string(rawOp));
            }
            OpCode op = static_cast<OpCode>(rawOp);

            auto needBytes = [&](size_t n) {
                if (ip + n > code.size()) fail(line, "Truncated instruction operand");
            };
            auto getU16 = [&]() -> uint16_t {
                needBytes(2);
                uint16_t v = static_cast<uint16_t>(code[ip]) |
                             (static_cast<uint16_t>(code[ip + 1]) << 8);
                ip += 2;
                return v;
            };

            switch (op) {
                case OpCode::OP_CONSTANT: {
                    uint16_t idx = getU16();
                    if (idx >= consts.size()) fail(line, "Constant index out of bounds");
                    break;
                }
                case OpCode::OP_DEFINE_GLOBAL: {
                    uint16_t idx = getU16();
                    needConstStr(idx, line);
                    needBytes(1);
                    ip++;
                    break;
                }
                case OpCode::OP_GET_GLOBAL:
                case OpCode::OP_SET_GLOBAL:
                case OpCode::OP_GET_MEMBER:
                case OpCode::OP_SET_MEMBER:
                case OpCode::OP_EXPORT:
                    needConstStr(getU16(), line);
                    break;
                case OpCode::OP_GET_UPVALUE:
                case OpCode::OP_SET_UPVALUE: {
                    uint16_t uvIdx = getU16();
                    if (uvIdx >= proto.upvalueCount) fail(line, "Upvalue index out of bounds");
                    break;
                }
                case OpCode::OP_GET_LOCAL:
                case OpCode::OP_SET_LOCAL:
                case OpCode::OP_BUILD_LIST:
                case OpCode::OP_BUILD_MAP:
                case OpCode::OP_INTERP:
                    (void)getU16();
                    break;
                case OpCode::OP_JUMP:
                case OpCode::OP_JUMP_IF_FALSE:
                case OpCode::OP_JUMP_IF_FALSE_KEEP:
                case OpCode::OP_JUMP_IF_TRUE_KEEP: {
                    uint16_t off = getU16();
                    size_t target = ip + off;
                    if (target >= code.size()) fail(line, "Forward jump target out of bounds");
                    jumpTargets.push_back(target);
                    break;
                }
                case OpCode::OP_LOOP: {
                    uint16_t off = getU16();
                    if (off > ip) fail(line, "Backward loop offset underflows code");
                    jumpTargets.push_back(ip - off);
                    break;
                }
                case OpCode::OP_CLOSURE: {
                    uint16_t pidx = getU16();
                    if (pidx >= mod.protos.size()) fail(line, "Closure prototype index out of bounds");
                    size_t uvCount = mod.protos[pidx].upvalueCount;
                    needBytes(uvCount * 3);
                    for (size_t u = 0; u < uvCount; ++u) {
                        uint8_t isLoc = code[ip++];
                        if (isLoc > 1) fail(line, "Invalid upvalue locality flag");
                        uint16_t uvIdx = getU16();
                        if (isLoc == 0 && uvIdx >= proto.upvalueCount) {
                            fail(line, "Closure non-local upvalue index out of bounds");
                        }
                    }
                    break;
                }
                case OpCode::OP_CALL:
                case OpCode::OP_SLICE:
                    needBytes(1);
                    ip++;
                    break;
                case OpCode::OP_STRUCT: {
                    uint16_t sidx = getU16();
                    if (sidx >= mod.structs.size()) fail(line, "Struct index out of bounds");
                    break;
                }
                case OpCode::OP_PUSH_TRY: {
                    uint16_t cIp = getU16();
                    uint16_t fIp = getU16();
                    if (cIp != 0xFFFF) {
                        if (cIp >= code.size()) fail(line, "Catch handler target out of bounds");
                        jumpTargets.push_back(cIp);
                    }
                    if (fIp != 0xFFFF) {
                        if (fIp >= code.size()) fail(line, "Finally handler target out of bounds");
                        jumpTargets.push_back(fIp);
                    }
                    break;
                }
                case OpCode::OP_IMPORT: {
                    needConstStr(getU16(), line);
                    needConstStr(getU16(), line);
                    break;
                }
                default:
                    break;
            }
        }

        for (size_t t : jumpTargets) {
            if (t >= isBoundary.size() || !isBoundary[t]) {
                fail(1, "Jump or handler target does not land on an instruction boundary");
            }
        }
    }
}

BytecodeModule deserializeBytecode(const std::vector<uint8_t>& bytes, const std::string& filename) {
    if (bytes.size() < 14) {
        throw DragonError(ErrorCategory::Runtime, SourceSpan{filename, 1, 1, 0, 0},
                          "Invalid .drnc file: too short");
    }
    uint64_t expectedHash = 0;
    for (int i = 0; i < 8; ++i) {
        expectedHash |= static_cast<uint64_t>(bytes[bytes.size() - 8 + i]) << (i * 8);
    }
    uint64_t actualHash = fnv1a64(bytes.data(), bytes.size() - 8);
    if (expectedHash != actualHash) {
        throw DragonError(ErrorCategory::Runtime, SourceSpan{filename, 1, 1, 0, 0},
                          "Corrupted .drnc bytecode checksum");
    }

    std::vector<uint8_t> payload(bytes.begin(), bytes.end() - 8);
    BinaryReader rd(payload, filename);
    for (int i = 0; i < 4; ++i) {
        if (rd.readU8() != DRNC_MAGIC[i]) {
            throw DragonError(ErrorCategory::Runtime, SourceSpan{filename, 1, 1, 0, 0},
                              "Invalid .drnc magic header");
        }
    }
    uint16_t ver = rd.readU16();
    if (ver != DRNC_VERSION) {
        throw DragonError(ErrorCategory::Runtime, SourceSpan{filename, 1, 1, 0, 0},
                          "Incompatible .drnc version: " + std::to_string(ver));
    }

    BytecodeModule mod;
    uint32_t numStructs = rd.readU32();
    for (uint32_t s = 0; s < numStructs; ++s) {
        StructProto sp;
        sp.name = rd.readStr();
        uint16_t nf = rd.readU16();
        for (uint16_t i = 0; i < nf; ++i) sp.fields.push_back(rd.readStr());
        uint16_t nm = rd.readU16();
        for (uint16_t i = 0; i < nm; ++i) {
            std::string mname = rd.readStr();
            uint16_t mp = rd.readU16();
            sp.methods.emplace_back(std::move(mname), mp);
        }
        mod.structs.push_back(std::move(sp));
    }

    uint32_t numProtos = rd.readU32();
    if (numProtos == 0) {
        throw DragonError(ErrorCategory::Runtime, SourceSpan{filename, 1, 1, 0, 0},
                          "Invalid .drnc file: zero function prototypes");
    }
    for (uint32_t p = 0; p < numProtos; ++p) {
        FunctionProto fp;
        fp.name = rd.readStr();
        fp.minArity = rd.readU16();
        fp.maxArity = rd.readU16();
        fp.hasVariadic = rd.readU8() != 0;
        fp.upvalueCount = rd.readU16();
        for (uint16_t u = 0; u < fp.upvalueCount; ++u) {
            UpvalueDesc uv;
            uv.isLocal = rd.readU8() != 0;
            uv.index = rd.readU16();
            fp.upvalues.push_back(uv);
        }
        uint16_t ndef = rd.readU16();
        for (uint16_t d = 0; d < ndef; ++d) fp.defaultProtos.push_back(rd.readU16());

        uint32_t nconsts = rd.readU32();
        for (uint32_t c = 0; c < nconsts; ++c) {
            ConstTag tag = static_cast<ConstTag>(rd.readU8());
            switch (tag) {
                case ConstTag::TAG_NULL: fp.chunk.constants.push_back(Value()); break;
                case ConstTag::TAG_INT: fp.chunk.constants.push_back(Value(static_cast<int64_t>(rd.readU64()))); break;
                case ConstTag::TAG_FLOAT: {
                    uint64_t bits = rd.readU64();
                    double d = 0.0;
                    std::memcpy(&d, &bits, sizeof(d));
                    fp.chunk.constants.push_back(Value(d));
                    break;
                }
                case ConstTag::TAG_BOOL: fp.chunk.constants.push_back(Value(rd.readU8() != 0)); break;
                case ConstTag::TAG_STRING: fp.chunk.constants.push_back(Value(rd.readStr())); break;
                default:
                    throw DragonError(ErrorCategory::Runtime, SourceSpan{filename, 1, 1, 0, 0},
                                      "Invalid constant tag in .drnc");
            }
        }

        uint32_t codeLen = rd.readU32();
        if (codeLen > rd.remaining() || codeLen > 16ULL * 1024ULL * 1024ULL) {
            throw DragonError(ErrorCategory::Runtime, SourceSpan{filename, 1, 1, 0, 0},
                              "Invalid .drnc code length");
        }
        fp.chunk.code.resize(codeLen);
        for (uint32_t i = 0; i < codeLen; ++i) fp.chunk.code[i] = rd.readU8();
        fp.chunk.spans.resize(codeLen);
        for (uint32_t i = 0; i < codeLen; ++i) {
            uint32_t line = rd.readU32();
            fp.chunk.spans[i] = SourceSpan{filename, line, 1, 0, 0};
        }
        mod.protos.push_back(std::move(fp));
    }

    if (rd.remaining() != 0) {
        throw DragonError(ErrorCategory::Runtime, SourceSpan{filename, 1, 1, 0, 0},
                          "Unexpected trailing data in .drnc file");
    }

    verifyBytecodeModule(mod, filename);
    return mod;
}

} // namespace dragon
