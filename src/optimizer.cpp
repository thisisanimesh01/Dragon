#include "optimizer.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace dragon {

namespace {

struct DecodedInstr {
    size_t oldOffset = 0;
    OpCode op = OpCode::OP_NULL;
    std::vector<uint8_t> operands;
    SourceSpan span;
    bool isJumpTarget = false;
    bool removed = false;
    size_t newOffset = 0;
};

uint16_t readU16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

void writeU16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

size_t instrOperandLen(OpCode op, const Chunk& chunk, size_t opOffset, const BytecodeModule& mod) {
    switch (op) {
        case OpCode::OP_NULL:
        case OpCode::OP_TRUE:
        case OpCode::OP_FALSE:
        case OpCode::OP_POP:
        case OpCode::OP_DUP:
        case OpCode::OP_CLOSE_UPVALUE:
        case OpCode::OP_ADD:
        case OpCode::OP_SUB:
        case OpCode::OP_MUL:
        case OpCode::OP_DIV:
        case OpCode::OP_MOD:
        case OpCode::OP_NEG:
        case OpCode::OP_POS:
        case OpCode::OP_NOT:
        case OpCode::OP_EQ:
        case OpCode::OP_NEQ:
        case OpCode::OP_LT:
        case OpCode::OP_LE:
        case OpCode::OP_GT:
        case OpCode::OP_GE:
        case OpCode::OP_IN:
        case OpCode::OP_RETURN:
        case OpCode::OP_GET_INDEX:
        case OpCode::OP_SET_INDEX:
        case OpCode::OP_POP_TRY:
        case OpCode::OP_THROW:
        case OpCode::OP_END_FINALLY:
        case OpCode::OP_SAY:
            return 0;

        case OpCode::OP_CALL:
        case OpCode::OP_SLICE:
            return 1;

        case OpCode::OP_CONSTANT:
        case OpCode::OP_GET_GLOBAL:
        case OpCode::OP_SET_GLOBAL:
        case OpCode::OP_GET_LOCAL:
        case OpCode::OP_SET_LOCAL:
        case OpCode::OP_GET_UPVALUE:
        case OpCode::OP_SET_UPVALUE:
        case OpCode::OP_JUMP:
        case OpCode::OP_JUMP_IF_FALSE:
        case OpCode::OP_JUMP_IF_FALSE_KEEP:
        case OpCode::OP_JUMP_IF_TRUE_KEEP:
        case OpCode::OP_LOOP:
        case OpCode::OP_BUILD_LIST:
        case OpCode::OP_BUILD_MAP:
        case OpCode::OP_GET_MEMBER:
        case OpCode::OP_SET_MEMBER:
        case OpCode::OP_STRUCT:
        case OpCode::OP_INTERP:
        case OpCode::OP_EXPORT:
            return 2;

        case OpCode::OP_DEFINE_GLOBAL:
            return 3;

        case OpCode::OP_PUSH_TRY:
        case OpCode::OP_IMPORT:
            return 4;

        case OpCode::OP_CLOSURE: {
            if (opOffset + 3 > chunk.code.size()) return chunk.code.size() - opOffset - 1;
            uint16_t protoIdx = readU16(&chunk.code[opOffset + 1]);
            size_t uvs = (protoIdx < mod.protos.size()) ? mod.protos[protoIdx].upvalueCount : 0;
            return 2 + uvs * 3;
        }
    }
    return 0;
}

bool isForwardJump(OpCode op) {
    return op == OpCode::OP_JUMP ||
           op == OpCode::OP_JUMP_IF_FALSE ||
           op == OpCode::OP_JUMP_IF_FALSE_KEEP ||
           op == OpCode::OP_JUMP_IF_TRUE_KEEP;
}

bool isUnconditionalTerminator(OpCode op) {
    return op == OpCode::OP_RETURN ||
           op == OpCode::OP_THROW ||
           op == OpCode::OP_JUMP ||
           op == OpCode::OP_LOOP;
}

bool isPurePush(OpCode op) {
    return op == OpCode::OP_NULL ||
           op == OpCode::OP_TRUE ||
           op == OpCode::OP_FALSE ||
           op == OpCode::OP_CONSTANT ||
           op == OpCode::OP_DUP;
}

bool producesBool(OpCode op) {
    return op == OpCode::OP_TRUE ||
           op == OpCode::OP_FALSE ||
           op == OpCode::OP_EQ ||
           op == OpCode::OP_NEQ ||
           op == OpCode::OP_LT ||
           op == OpCode::OP_LE ||
           op == OpCode::OP_GT ||
           op == OpCode::OP_GE ||
           op == OpCode::OP_IN ||
           op == OpCode::OP_NOT;
}

bool constantsIdentical(const Value& a, const Value& b) {
    if (a.isNull() && b.isNull()) return true;
    if (a.isInt() && b.isInt()) return a.asInt() == b.asInt();
    if (a.isBool() && b.isBool()) return a.asBool() == b.asBool();
    if (a.isString() && b.isString()) return a.asString() == b.asString();
    if (a.isFloat() && b.isFloat()) {
        // Exact bitwise identity so -0.0 != +0.0 and NaN payloads are preserved
        uint64_t ba = 0, bb = 0;
        double da = a.asFloat(), db = b.asFloat();
        std::memcpy(&ba, &da, sizeof(ba));
        std::memcpy(&bb, &db, sizeof(bb));
        return ba == bb;
    }
    return false;
}

std::vector<DecodedInstr> decodeChunk(const Chunk& chunk, const BytecodeModule& mod) {
    std::vector<DecodedInstr> out;
    size_t i = 0;
    while (i < chunk.code.size()) {
        DecodedInstr di;
        di.oldOffset = i;
        di.op = static_cast<OpCode>(chunk.code[i]);
        di.span = (i < chunk.spans.size()) ? chunk.spans[i] : SourceSpan{};
        size_t len = instrOperandLen(di.op, chunk, i, mod);
        if (i + 1 + len > chunk.code.size()) {
            // Leave malformed chunk untouched for verifyBytecodeModule to report
            return {};
        }
        di.operands.assign(chunk.code.begin() + static_cast<std::ptrdiff_t>(i + 1),
                           chunk.code.begin() + static_cast<std::ptrdiff_t>(i + 1 + len));
        out.push_back(std::move(di));
        i += 1 + len;
    }
    return out;
}

void markJumpTargets(std::vector<DecodedInstr>& instrs,
                     std::unordered_map<size_t, size_t>& oldOffsetToIdx) {
    oldOffsetToIdx.clear();
    for (size_t idx = 0; idx < instrs.size(); ++idx) {
        instrs[idx].isJumpTarget = false;
        oldOffsetToIdx[instrs[idx].oldOffset] = idx;
    }
    if (!instrs.empty()) {
        instrs[0].isJumpTarget = true;
    }
    for (const auto& di : instrs) {
        if (di.removed) continue;
        size_t endOff = di.oldOffset + 1 + di.operands.size();
        if (isForwardJump(di.op) && di.operands.size() == 2) {
            size_t target = endOff + readU16(di.operands.data());
            auto it = oldOffsetToIdx.find(target);
            if (it != oldOffsetToIdx.end()) instrs[it->second].isJumpTarget = true;
        } else if (di.op == OpCode::OP_LOOP && di.operands.size() == 2) {
            uint16_t back = readU16(di.operands.data());
            if (back <= endOff) {
                auto it = oldOffsetToIdx.find(endOff - back);
                if (it != oldOffsetToIdx.end()) instrs[it->second].isJumpTarget = true;
            }
        } else if (di.op == OpCode::OP_PUSH_TRY && di.operands.size() == 4) {
            uint16_t catchIp = readU16(di.operands.data());
            uint16_t finallyIp = readU16(di.operands.data() + 2);
            if (catchIp != 0xFFFF) {
                auto it = oldOffsetToIdx.find(catchIp);
                if (it != oldOffsetToIdx.end()) instrs[it->second].isJumpTarget = true;
            }
            if (finallyIp != 0xFFFF) {
                auto it = oldOffsetToIdx.find(finallyIp);
                if (it != oldOffsetToIdx.end()) instrs[it->second].isJumpTarget = true;
            }
        }
    }
}

void optimizeFunctionChunk(FunctionProto& proto,
                           const BytecodeModule& mod,
                           OptimizationStats* stats) {
    Chunk& chunk = proto.chunk;
    if (chunk.code.empty()) return;

    auto instrs = decodeChunk(chunk, mod);
    if (instrs.empty()) return;

    std::unordered_map<size_t, size_t> oldOffsetToIdx;
    markJumpTargets(instrs, oldOffsetToIdx);

    // Build exact target map before modifying instructions (oldOffset -> targetOldOffset)
    struct JumpFixup {
        bool isForward = false;
        bool isLoop = false;
        bool isTry = false;
        size_t targetOld = 0;
        uint16_t catchOld = 0xFFFF;
        uint16_t finallyOld = 0xFFFF;
    };
    std::vector<JumpFixup> fixups(instrs.size());
    for (size_t i = 0; i < instrs.size(); ++i) {
        const auto& di = instrs[i];
        size_t endOff = di.oldOffset + 1 + di.operands.size();
        if (isForwardJump(di.op) && di.operands.size() == 2) {
            fixups[i].isForward = true;
            fixups[i].targetOld = endOff + readU16(di.operands.data());
        } else if (di.op == OpCode::OP_LOOP && di.operands.size() == 2) {
            uint16_t back = readU16(di.operands.data());
            fixups[i].isLoop = true;
            fixups[i].targetOld = (back <= endOff) ? (endOff - back) : 0;
        } else if (di.op == OpCode::OP_PUSH_TRY && di.operands.size() == 4) {
            fixups[i].isTry = true;
            fixups[i].catchOld = readU16(di.operands.data());
            fixups[i].finallyOld = readU16(di.operands.data() + 2);
        }
    }

    // Pass A: Dead-code elimination after unconditional terminators
    bool unreachable = false;
    for (size_t i = 0; i < instrs.size(); ++i) {
        if (instrs[i].isJumpTarget) {
            unreachable = false;
        }
        if (unreachable) {
            instrs[i].removed = true;
            if (stats) stats->deadCodeEliminated++;
            continue;
        }
        if (isUnconditionalTerminator(instrs[i].op)) {
            unreachable = true;
        }
    }

    // Pass B: Safe peephole & redundant stack-op elimination
    auto nextLive = [&](size_t from) -> size_t {
        size_t j = from + 1;
        while (j < instrs.size() && instrs[j].removed) j++;
        return j;
    };

    for (size_t i = 0; i < instrs.size(); ++i) {
        if (instrs[i].removed) continue;
        size_t j = nextLive(i);
        if (j >= instrs.size()) break;

        // 1. pure push followed by OP_POP (where OP_POP is not a jump target) -> remove both
        if (isPurePush(instrs[i].op) && instrs[j].op == OpCode::OP_POP && !instrs[j].isJumpTarget) {
            instrs[i].removed = true;
            instrs[j].removed = true;
            if (stats) stats->peepholeApplied++;
            continue;
        }

        // 2. OP_TRUE; OP_NOT -> OP_FALSE, OP_FALSE; OP_NOT -> OP_TRUE
        if ((instrs[i].op == OpCode::OP_TRUE || instrs[i].op == OpCode::OP_FALSE) &&
            instrs[j].op == OpCode::OP_NOT && !instrs[j].isJumpTarget) {
            instrs[i].op = (instrs[i].op == OpCode::OP_TRUE) ? OpCode::OP_FALSE : OpCode::OP_TRUE;
            instrs[j].removed = true;
            if (stats) stats->peepholeApplied++;
            continue;
        }

        // 3. Boolean-producing op followed by OP_NOT; OP_NOT -> drop both OP_NOTs
        if (producesBool(instrs[i].op) && instrs[j].op == OpCode::OP_NOT && !instrs[j].isJumpTarget) {
            size_t k = nextLive(j);
            if (k < instrs.size() && instrs[k].op == OpCode::OP_NOT && !instrs[k].isJumpTarget) {
                instrs[j].removed = true;
                instrs[k].removed = true;
                if (stats) stats->peepholeApplied++;
                continue;
            }
        }
    }

    // Pass C: Jump threading (forward unconditional jump -> forward unconditional jump)
    auto findFirstLiveAtOrAfter = [&](size_t targetOld) -> size_t {
        auto it = oldOffsetToIdx.find(targetOld);
        if (it == oldOffsetToIdx.end()) return instrs.size();
        size_t idx = it->second;
        while (idx < instrs.size() && instrs[idx].removed) idx++;
        return idx;
    };

    for (size_t i = 0; i < instrs.size(); ++i) {
        if (instrs[i].removed || !fixups[i].isForward) continue;
        size_t curTargetOld = fixups[i].targetOld;
        for (int hops = 0; hops < 8; ++hops) {
            size_t tidx = findFirstLiveAtOrAfter(curTargetOld);
            if (tidx >= instrs.size() || !fixups[tidx].isForward || instrs[tidx].op != OpCode::OP_JUMP) {
                break;
            }
            if (fixups[tidx].targetOld <= curTargetOld) break; // forward-only safety
            curTargetOld = fixups[tidx].targetOld;
            fixups[i].targetOld = curTargetOld;
            if (stats) stats->jumpsSimplified++;
        }
    }

    // Compute new offsets (iterating once after removing zero-offset OP_JUMP)
    size_t chunkOldEnd = chunk.code.size();
    auto computeNewOffsets = [&]() {
        size_t off = 0;
        for (auto& di : instrs) {
            di.newOffset = off;
            if (!di.removed) {
                off += 1 + di.operands.size();
            }
        }
        return off;
    };
    auto resolveNewOffset = [&](size_t targetOld, size_t totalNewSize) -> size_t {
        if (targetOld == chunkOldEnd) return totalNewSize;
        size_t idx = findFirstLiveAtOrAfter(targetOld);
        if (idx >= instrs.size()) return totalNewSize;
        return instrs[idx].newOffset;
    };

    size_t totalNewSize = computeNewOffsets();
    bool removedZeroJump = false;
    for (size_t i = 0; i < instrs.size(); ++i) {
        if (instrs[i].removed || instrs[i].op != OpCode::OP_JUMP) continue;
        size_t newEnd = instrs[i].newOffset + 1 + instrs[i].operands.size();
        size_t newTgt = resolveNewOffset(fixups[i].targetOld, totalNewSize);
        if (newTgt == newEnd) {
            instrs[i].removed = true;
            removedZeroJump = true;
            if (stats) stats->jumpsSimplified++;
        }
    }
    if (removedZeroJump) {
        totalNewSize = computeNewOffsets();
    }

    // Patch jump / loop / try targets
    for (size_t i = 0; i < instrs.size(); ++i) {
        if (instrs[i].removed) continue;
        size_t newEnd = instrs[i].newOffset + 1 + instrs[i].operands.size();
        if (fixups[i].isForward) {
            size_t newTgt = resolveNewOffset(fixups[i].targetOld, totalNewSize);
            if (newTgt >= newEnd && (newTgt - newEnd) <= 0xFFFF) {
                writeU16(instrs[i].operands.data(), static_cast<uint16_t>(newTgt - newEnd));
            }
        } else if (fixups[i].isLoop) {
            size_t newTgt = resolveNewOffset(fixups[i].targetOld, totalNewSize);
            if (newEnd >= newTgt && (newEnd - newTgt) <= 0xFFFF) {
                writeU16(instrs[i].operands.data(), static_cast<uint16_t>(newEnd - newTgt));
            }
        } else if (fixups[i].isTry) {
            if (fixups[i].catchOld != 0xFFFF) {
                size_t newCatch = resolveNewOffset(fixups[i].catchOld, totalNewSize);
                writeU16(instrs[i].operands.data(), static_cast<uint16_t>(newCatch));
            }
            if (fixups[i].finallyOld != 0xFFFF) {
                size_t newFin = resolveNewOffset(fixups[i].finallyOld, totalNewSize);
                writeU16(instrs[i].operands.data() + 2, static_cast<uint16_t>(newFin));
            }
        }
    }

    // Pass D: Constant-pool compaction and deduplication
    std::vector<Value> newConsts;
    std::unordered_map<uint16_t, uint16_t> oldToNewConst;
    auto remapConst = [&](uint16_t oldIdx) -> uint16_t {
        auto it = oldToNewConst.find(oldIdx);
        if (it != oldToNewConst.end()) return it->second;
        if (oldIdx >= chunk.constants.size()) return oldIdx;
        const Value& val = chunk.constants[oldIdx];
        for (size_t k = 0; k < newConsts.size(); ++k) {
            if (constantsIdentical(newConsts[k], val)) {
                uint16_t mapped = static_cast<uint16_t>(k);
                oldToNewConst[oldIdx] = mapped;
                return mapped;
            }
        }
        uint16_t mapped = static_cast<uint16_t>(newConsts.size());
        newConsts.push_back(val);
        oldToNewConst[oldIdx] = mapped;
        return mapped;
    };

    for (auto& di : instrs) {
        if (di.removed) continue;
        switch (di.op) {
            case OpCode::OP_CONSTANT:
            case OpCode::OP_DEFINE_GLOBAL:
            case OpCode::OP_GET_GLOBAL:
            case OpCode::OP_SET_GLOBAL:
            case OpCode::OP_GET_MEMBER:
            case OpCode::OP_SET_MEMBER:
            case OpCode::OP_EXPORT:
                if (di.operands.size() >= 2) {
                    writeU16(di.operands.data(), remapConst(readU16(di.operands.data())));
                }
                break;
            case OpCode::OP_IMPORT:
                if (di.operands.size() >= 4) {
                    writeU16(di.operands.data(), remapConst(readU16(di.operands.data())));
                    writeU16(di.operands.data() + 2, remapConst(readU16(di.operands.data() + 2)));
                }
                break;
            default:
                break;
        }
    }

    if (stats && newConsts.size() < chunk.constants.size()) {
        stats->constantsCompacted += (chunk.constants.size() - newConsts.size());
    }

    // Re-emit compacted chunk
    Chunk rebuilt;
    rebuilt.constants = std::move(newConsts);
    rebuilt.code.reserve(totalNewSize);
    rebuilt.spans.reserve(totalNewSize);
    for (const auto& di : instrs) {
        if (di.removed) continue;
        rebuilt.write(static_cast<uint8_t>(di.op), di.span);
        for (uint8_t b : di.operands) {
            rebuilt.write(b, di.span);
        }
    }
    chunk = std::move(rebuilt);
}

} // namespace

size_t countBytecodeInstructions(const BytecodeModule& mod) {
    size_t total = 0;
    for (const auto& proto : mod.protos) {
        size_t i = 0;
        while (i < proto.chunk.code.size()) {
            OpCode op = static_cast<OpCode>(proto.chunk.code[i]);
            size_t len = instrOperandLen(op, proto.chunk, i, mod);
            if (i + 1 + len > proto.chunk.code.size()) break;
            total++;
            i += 1 + len;
        }
    }
    return total;
}

size_t countBytecodeConstants(const BytecodeModule& mod) {
    size_t total = 0;
    for (const auto& proto : mod.protos) {
        total += proto.chunk.constants.size();
    }
    return total;
}

void optimizeBytecodeModule(BytecodeModule& mod,
                            OptimizationLevel level,
                            OptimizationStats* stats) {
    if (stats) {
        stats->instructionsBefore = countBytecodeInstructions(mod);
        stats->constantsBefore = countBytecodeConstants(mod);
    }

    if (level >= OptimizationLevel::O1) {
        for (auto& proto : mod.protos) {
            optimizeFunctionChunk(proto, mod, stats);
        }
    }

    if (stats) {
        stats->instructionsAfter = countBytecodeInstructions(mod);
        stats->constantsAfter = countBytecodeConstants(mod);
    }

    verifyBytecodeModule(mod);
}

std::string formatOptimizationStats(const OptimizationStats& stats, OptimizationLevel level) {
    std::ostringstream oss;
    oss << "[OPT] level=-O" << static_cast<int>(level)
        << " instr=" << stats.instructionsBefore << "->" << stats.instructionsAfter
        << " const=" << stats.constantsBefore << "->" << stats.constantsAfter
        << " folds=" << stats.constantFolds
        << " prop=" << stats.constPropagations
        << " cf=" << stats.controlFlowSimplified
        << " dce=" << stats.deadCodeEliminated
        << " peep=" << stats.peepholeApplied
        << " jumps=" << stats.jumpsSimplified
        << " cpool=" << stats.constantsCompacted
        << " time_ms=" << std::fixed << std::setprecision(3) << stats.compileDurationMs
        << "\n";
    return oss.str();
}

} // namespace dragon
