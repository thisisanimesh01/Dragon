#ifndef DRAGON_BYTECODE_H
#define DRAGON_BYTECODE_H

#include "diagnostic.h"
#include "value.h"
#include <cstdint>
#include <string>
#include <vector>

namespace dragon {

enum class OpCode : uint8_t {
    OP_CONSTANT = 0,
    OP_NULL,
    OP_TRUE,
    OP_FALSE,
    OP_POP,
    OP_DUP,

    OP_DEFINE_GLOBAL,
    OP_GET_GLOBAL,
    OP_SET_GLOBAL,
    OP_GET_LOCAL,
    OP_SET_LOCAL,
    OP_GET_UPVALUE,
    OP_SET_UPVALUE,
    OP_CLOSE_UPVALUE,

    OP_ADD,
    OP_SUB,
    OP_MUL,
    OP_DIV,
    OP_MOD,
    OP_NEG,
    OP_POS,
    OP_NOT,

    OP_EQ,
    OP_NEQ,
    OP_LT,
    OP_LE,
    OP_GT,
    OP_GE,
    OP_IN,

    OP_JUMP,
    OP_JUMP_IF_FALSE,
    OP_JUMP_IF_FALSE_KEEP,
    OP_JUMP_IF_TRUE_KEEP,
    OP_LOOP,

    OP_CLOSURE,
    OP_CALL,
    OP_RETURN,

    OP_BUILD_LIST,
    OP_BUILD_MAP,
    OP_GET_INDEX,
    OP_SET_INDEX,
    OP_SLICE,
    OP_GET_MEMBER,
    OP_SET_MEMBER,
    OP_STRUCT,

    OP_PUSH_TRY,
    OP_POP_TRY,
    OP_THROW,
    OP_END_FINALLY,

    OP_SAY,
    OP_INTERP,
    OP_IMPORT,
    OP_EXPORT
};

struct UpvalueDesc {
    bool isLocal = false;
    uint16_t index = 0;
};

struct StructProto {
    std::string name;
    std::vector<std::string> fields;
    std::vector<std::pair<std::string, uint16_t>> methods; // method name -> proto index
};

struct Chunk {
    std::vector<uint8_t> code;
    std::vector<Value> constants;
    std::vector<SourceSpan> spans;

    void write(uint8_t byte, const SourceSpan& span);
    void writeUint16(uint16_t val, const SourceSpan& span);
    uint16_t addConstant(const Value& val);
};

struct FunctionProto {
    std::string name;
    uint16_t minArity = 0;
    uint16_t maxArity = 0;
    bool hasVariadic = false;
    uint16_t upvalueCount = 0;
    std::vector<UpvalueDesc> upvalues;
    std::vector<uint16_t> defaultProtos; // optional default-value thunk proto indices
    Chunk chunk;
};

struct BytecodeModule {
    std::vector<FunctionProto> protos; // proto 0 is top-level <main>
    std::vector<StructProto> structs;
};

std::string disassembleModule(const BytecodeModule& mod);

// Comprehensive static bytecode verifier (never execute unverified bytecode)
void verifyBytecodeModule(const BytecodeModule& mod, const std::string& filename = "<bytecode>");

// Versioned .drnc binary serialization & validation
std::vector<uint8_t> serializeBytecode(const BytecodeModule& mod);
BytecodeModule deserializeBytecode(const std::vector<uint8_t>& bytes, const std::string& filename = "<bytecode>");

} // namespace dragon

#endif // DRAGON_BYTECODE_H
