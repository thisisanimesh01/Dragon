#include "compiler.h"

#include <chrono>
#include <limits>

namespace dragon {

void BytecodeCompiler::emitByte(uint8_t b, const SourceSpan& span) {
    chunk().write(b, span);
}

void BytecodeCompiler::emitOp(OpCode op, const SourceSpan& span) {
    chunk().write(static_cast<uint8_t>(op), span);
}

void BytecodeCompiler::emitOpU16(OpCode op, uint16_t arg, const SourceSpan& span) {
    emitOp(op, span);
    chunk().writeUint16(arg, span);
}

size_t BytecodeCompiler::emitJump(OpCode op, const SourceSpan& span) {
    emitOp(op, span);
    emitByte(0xFF, span);
    emitByte(0xFF, span);
    return chunk().code.size() - 2;
}

void BytecodeCompiler::patchJump(size_t offset, const SourceSpan& span) {
    size_t jump = chunk().code.size() - offset - 2;
    if (jump > std::numeric_limits<uint16_t>::max()) {
        throw DragonError(ErrorCategory::Syntax, span, "Bytecode jump offset too large");
    }
    chunk().code[offset] = static_cast<uint8_t>(jump & 0xFF);
    chunk().code[offset + 1] = static_cast<uint8_t>((jump >> 8) & 0xFF);
}

void BytecodeCompiler::emitLoop(size_t loopStart, const SourceSpan& span) {
    emitOp(OpCode::OP_LOOP, span);
    size_t offset = chunk().code.size() - loopStart + 2;
    if (offset > std::numeric_limits<uint16_t>::max()) {
        throw DragonError(ErrorCategory::Syntax, span, "Loop body too large for bytecode jump");
    }
    chunk().writeUint16(static_cast<uint16_t>(offset), span);
}

uint16_t BytecodeCompiler::makeStringConst(const std::string& s) {
    return chunk().addConstant(Value(s));
}

void BytecodeCompiler::beginScope() {
    cur().scopeDepth++;
}

void BytecodeCompiler::endScope(const SourceSpan& span) {
    cur().scopeDepth--;
    while (!cur().locals.empty() && cur().locals.back().depth > cur().scopeDepth) {
        if (cur().locals.back().isCaptured) {
            emitOp(OpCode::OP_CLOSE_UPVALUE, span);
        } else {
            emitOp(OpCode::OP_POP, span);
        }
        cur().locals.pop_back();
    }
}

void BytecodeCompiler::addLocal(const std::string& name, bool isConst) {
    cur().locals.push_back(Local{name, cur().scopeDepth, false, isConst, false, Value{}});
}

int BytecodeCompiler::resolveLocal(size_t stateIdx, const std::string& name, bool* outIsConst) {
    const auto& locals = states_[stateIdx].locals;
    for (int i = static_cast<int>(locals.size()) - 1; i >= 0; --i) {
        if (locals[static_cast<size_t>(i)].name == name) {
            if (outIsConst) *outIsConst = locals[static_cast<size_t>(i)].isConst;
            return i;
        }
    }
    return -1;
}

int BytecodeCompiler::resolveUpvalue(size_t stateIdx, const std::string& name, bool* outIsConst) {
    if (stateIdx == 0) return -1;
    int local = resolveLocal(stateIdx - 1, name, outIsConst);
    if (local != -1) {
        states_[stateIdx - 1].locals[static_cast<size_t>(local)].isCaptured = true;
        auto& uvs = states_[stateIdx].upvalues;
        for (size_t i = 0; i < uvs.size(); ++i) {
            if (uvs[i].isLocal && uvs[i].index == static_cast<uint16_t>(local)) {
                return static_cast<int>(i);
            }
        }
        uvs.push_back(UpvalueDesc{true, static_cast<uint16_t>(local)});
        return static_cast<int>(uvs.size() - 1);
    }
    int upval = resolveUpvalue(stateIdx - 1, name, outIsConst);
    if (upval != -1) {
        auto& uvs = states_[stateIdx].upvalues;
        for (size_t i = 0; i < uvs.size(); ++i) {
            if (!uvs[i].isLocal && uvs[i].index == static_cast<uint16_t>(upval)) {
                return static_cast<int>(i);
            }
        }
        uvs.push_back(UpvalueDesc{false, static_cast<uint16_t>(upval)});
        return static_cast<int>(uvs.size() - 1);
    }
    return -1;
}

BytecodeModule BytecodeCompiler::compile(const Program& program, const std::string& moduleName) {
    auto t0 = std::chrono::steady_clock::now();
    stats_ = OptimizationStats{};
    module_ = BytecodeModule{};
    states_.clear();

    FunctionProto mainProto;
    mainProto.name = moduleName;
    module_.protos.push_back(std::move(mainProto));

    FnState mainState;
    mainState.protoIndex = 0;
    mainState.scopeDepth = 0;
    mainState.locals.push_back(Local{"<script>", 0, false, true, false, Value{}});
    states_.push_back(std::move(mainState));

    for (const auto& stmt : program.statements) {
        compileStmt(stmt.get());
    }

    SourceSpan endSpan{moduleName, 1, 1, 0, 0};
    emitOp(OpCode::OP_NULL, endSpan);
    emitOp(OpCode::OP_RETURN, endSpan);

    optimizeBytecodeModule(module_, optLevel_, &stats_);
    auto t1 = std::chrono::steady_clock::now();
    stats_.compileDurationMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return std::move(module_);
}

void BytecodeCompiler::compileBlock(const BlockStmt* block) {
    if (!block) return;
    beginScope();
    for (const auto& stmt : block->statements) {
        compileStmt(stmt.get());
    }
    endScope(block->span);
}

void BytecodeCompiler::compileFunction(const std::string& name,
                                       const std::vector<ParamSpec>& params,
                                       const BlockStmt* body,
                                       const SourceSpan& span,
                                       bool hasThis) {
    FunctionProto proto;
    proto.name = name;
    proto.hasVariadic = !params.empty() && params.back().isVariadic;
    proto.minArity = 0;
    for (const auto& p : params) {
        if (!p.isVariadic && !p.defaultValue) {
            proto.minArity++;
        }
    }
    proto.maxArity = proto.hasVariadic ? std::numeric_limits<uint16_t>::max()
                                       : static_cast<uint16_t>(params.size());

    size_t protoIdx = module_.protos.size();
    module_.protos.push_back(std::move(proto));

    // Compile default parameter thunks in the enclosing scope
    std::vector<uint16_t> defaultProtos;
    for (const auto& p : params) {
        if (p.defaultValue) {
            FunctionProto defProto;
            defProto.name = name + "$default_" + p.name;
            size_t dpIdx = module_.protos.size();
            module_.protos.push_back(std::move(defProto));

            FnState dpState;
            dpState.protoIndex = dpIdx;
            dpState.scopeDepth = 1;
            dpState.locals.push_back(Local{"", 1, false, true, false, Value{}});
            states_.push_back(std::move(dpState));

            compileExpr(p.defaultValue.get());
            emitOp(OpCode::OP_RETURN, p.defaultValue->span);

            module_.protos[dpIdx].upvalueCount = static_cast<uint16_t>(cur().upvalues.size());
            module_.protos[dpIdx].upvalues = cur().upvalues;
            states_.pop_back();
            defaultProtos.push_back(static_cast<uint16_t>(dpIdx));
        } else {
            defaultProtos.push_back(0xFFFF);
        }
    }
    module_.protos[protoIdx].defaultProtos = std::move(defaultProtos);

    FnState fnState;
    fnState.protoIndex = protoIdx;
    fnState.scopeDepth = 1;
    fnState.locals.push_back(Local{hasThis ? "this" : "", 1, false, true, false, Value{}});
    for (const auto& p : params) {
        fnState.locals.push_back(Local{p.name, 1, false, false, false, Value{}});
    }
    states_.push_back(std::move(fnState));

    if (body) {
        for (const auto& st : body->statements) {
            compileStmt(st.get());
        }
    }
    emitOp(OpCode::OP_NULL, span);
    emitOp(OpCode::OP_RETURN, span);

    auto uvs = cur().upvalues;
    module_.protos[protoIdx].upvalueCount = static_cast<uint16_t>(uvs.size());
    module_.protos[protoIdx].upvalues = std::move(uvs);
    states_.pop_back();

    emitOpU16(OpCode::OP_CLOSURE, static_cast<uint16_t>(protoIdx), span);
    for (const auto& uv : module_.protos[protoIdx].upvalues) {
        emitByte(uv.isLocal ? 1 : 0, span);
        chunk().writeUint16(uv.index, span);
    }
}

void BytecodeCompiler::compileStmt(const Stmt* stmt) {
    if (!stmt) return;

    if (auto* letStmt = dynamic_cast<const LetStmt*>(stmt)) {
        compileExpr(letStmt->initializer.get());
        if (cur().scopeDepth == 0) {
            uint16_t nameIdx = makeStringConst(letStmt->name);
            emitOpU16(OpCode::OP_DEFINE_GLOBAL, nameIdx, letStmt->span);
            emitByte(letStmt->isConst ? 1 : 0, letStmt->span);
        } else {
            addLocal(letStmt->name, letStmt->isConst);
            if (optLevel_ >= OptimizationLevel::O1 && letStmt->isConst) {
                Value cval;
                if (tryEvalPureLiteral(letStmt->initializer.get(), cval)) {
                    cur().locals.back().hasConstVal = true;
                    cur().locals.back().constVal = std::move(cval);
                }
            }
        }
    } else if (auto* sayStmt = dynamic_cast<const SayStmt*>(stmt)) {
        compileExpr(sayStmt->expr.get());
        emitOp(OpCode::OP_SAY, sayStmt->span);
    } else if (auto* exprStmt = dynamic_cast<const ExprStmt*>(stmt)) {
        compileExpr(exprStmt->expr.get());
        emitOp(OpCode::OP_POP, exprStmt->span);
    } else if (auto* blockStmt = dynamic_cast<const BlockStmt*>(stmt)) {
        compileBlock(blockStmt);
    } else if (auto* ifStmt = dynamic_cast<const IfStmt*>(stmt)) {
        if (optLevel_ >= OptimizationLevel::O1) {
            Value condVal;
            if (tryEvalPureLiteral(ifStmt->condition.get(), condVal) && condVal.isBool()) {
                stats_.controlFlowSimplified++;
                if (condVal.asBool()) {
                    compileBlock(ifStmt->thenBranch.get());
                } else if (ifStmt->elseBranch) {
                    compileStmt(ifStmt->elseBranch.get());
                }
                return;
            }
        }
        compileExpr(ifStmt->condition.get());
        size_t thenJump = emitJump(OpCode::OP_JUMP_IF_FALSE, ifStmt->span);
        compileBlock(ifStmt->thenBranch.get());
        size_t elseJump = emitJump(OpCode::OP_JUMP, ifStmt->span);
        patchJump(thenJump, ifStmt->span);
        if (ifStmt->elseBranch) {
            compileStmt(ifStmt->elseBranch.get());
        }
        patchJump(elseJump, ifStmt->span);
    } else if (auto* whileStmt = dynamic_cast<const WhileStmt*>(stmt)) {
        if (optLevel_ >= OptimizationLevel::O1) {
            Value condVal;
            if (tryEvalPureLiteral(whileStmt->condition.get(), condVal) && condVal.isBool() && !condVal.asBool()) {
                stats_.controlFlowSimplified++;
                return;
            }
        }
        size_t loopStart = chunk().code.size();
        cur().loops.push_back(LoopContext{loopStart, cur().scopeDepth, cur().activeFinallyBlocks.size(), {}});

        compileExpr(whileStmt->condition.get());
        size_t exitJump = emitJump(OpCode::OP_JUMP_IF_FALSE, whileStmt->span);
        compileBlock(whileStmt->body.get());
        emitLoop(loopStart, whileStmt->span);
        patchJump(exitJump, whileStmt->span);

        for (size_t bj : cur().loops.back().breakJumps) {
            patchJump(bj, whileStmt->span);
        }
        cur().loops.pop_back();
    } else if (auto* forStmt = dynamic_cast<const ForStmt*>(stmt)) {
        beginScope();
        compileExpr(forStmt->iterable.get());
        addLocal("__for_seq", true);
        uint16_t seqSlot = static_cast<uint16_t>(cur().locals.size() - 1);

        emitOp(OpCode::OP_NULL, forStmt->span);
        addLocal("__for_idx", false);
        uint16_t idxSlot = static_cast<uint16_t>(cur().locals.size() - 1);
        emitOpU16(OpCode::OP_CONSTANT, chunk().addConstant(Value(int64_t(0))), forStmt->span);
        emitOpU16(OpCode::OP_SET_LOCAL, idxSlot, forStmt->span);
        emitOp(OpCode::OP_POP, forStmt->span);

        // Snapshot/normalize iterable: if map -> keys(seq), if list -> slice(seq, 0, len(seq))
        // We emit a helper call or use OP_GET_GLOBAL("len")
        emitOpU16(OpCode::OP_GET_GLOBAL, makeStringConst("type"), forStmt->span);
        emitOpU16(OpCode::OP_GET_LOCAL, seqSlot, forStmt->span);
        emitOp(OpCode::OP_CALL, forStmt->span);
        emitByte(1, forStmt->span);
        emitOpU16(OpCode::OP_CONSTANT, makeStringConst("map"), forStmt->span);
        emitOp(OpCode::OP_EQ, forStmt->span);
        size_t notMapJump = emitJump(OpCode::OP_JUMP_IF_FALSE, forStmt->span);
        emitOpU16(OpCode::OP_GET_GLOBAL, makeStringConst("keys"), forStmt->span);
        emitOpU16(OpCode::OP_GET_LOCAL, seqSlot, forStmt->span);
        emitOp(OpCode::OP_CALL, forStmt->span);
        emitByte(1, forStmt->span);
        emitOpU16(OpCode::OP_SET_LOCAL, seqSlot, forStmt->span);
        emitOp(OpCode::OP_POP, forStmt->span);
        patchJump(notMapJump, forStmt->span);

        emitOpU16(OpCode::OP_GET_GLOBAL, makeStringConst("type"), forStmt->span);
        emitOpU16(OpCode::OP_GET_LOCAL, seqSlot, forStmt->span);
        emitOp(OpCode::OP_CALL, forStmt->span);
        emitByte(1, forStmt->span);
        emitOpU16(OpCode::OP_CONSTANT, makeStringConst("list"), forStmt->span);
        emitOp(OpCode::OP_EQ, forStmt->span);
        size_t notListJump = emitJump(OpCode::OP_JUMP_IF_FALSE, forStmt->span);
        emitOpU16(OpCode::OP_GET_GLOBAL, makeStringConst("slice"), forStmt->span);
        emitOpU16(OpCode::OP_GET_LOCAL, seqSlot, forStmt->span);
        emitOpU16(OpCode::OP_CONSTANT, chunk().addConstant(Value(int64_t(0))), forStmt->span);
        emitOpU16(OpCode::OP_GET_GLOBAL, makeStringConst("len"), forStmt->span);
        emitOpU16(OpCode::OP_GET_LOCAL, seqSlot, forStmt->span);
        emitOp(OpCode::OP_CALL, forStmt->span);
        emitByte(1, forStmt->span);
        emitOp(OpCode::OP_CALL, forStmt->span);
        emitByte(3, forStmt->span);
        emitOpU16(OpCode::OP_SET_LOCAL, seqSlot, forStmt->span);
        emitOp(OpCode::OP_POP, forStmt->span);
        patchJump(notListJump, forStmt->span);

        size_t loopStart = chunk().code.size();
        // Condition: idx < len(seq)
        emitOpU16(OpCode::OP_GET_LOCAL, idxSlot, forStmt->span);
        emitOpU16(OpCode::OP_GET_GLOBAL, makeStringConst("len"), forStmt->span);
        emitOpU16(OpCode::OP_GET_LOCAL, seqSlot, forStmt->span);
        emitOp(OpCode::OP_CALL, forStmt->span);
        emitByte(1, forStmt->span);
        emitOp(OpCode::OP_LT, forStmt->span);
        size_t exitJump = emitJump(OpCode::OP_JUMP_IF_FALSE, forStmt->span);

        // Bind loop variable + increment idx
        int forOuterDepth = cur().scopeDepth;
        beginScope();
        emitOpU16(OpCode::OP_GET_LOCAL, seqSlot, forStmt->span);
        emitOpU16(OpCode::OP_GET_LOCAL, idxSlot, forStmt->span);
        emitOp(OpCode::OP_GET_INDEX, forStmt->span);
        addLocal(forStmt->varName, false);

        emitOpU16(OpCode::OP_GET_LOCAL, idxSlot, forStmt->span);
        emitOpU16(OpCode::OP_CONSTANT, chunk().addConstant(Value(int64_t(1))), forStmt->span);
        emitOp(OpCode::OP_ADD, forStmt->span);
        emitOpU16(OpCode::OP_SET_LOCAL, idxSlot, forStmt->span);
        emitOp(OpCode::OP_POP, forStmt->span);

        cur().loops.push_back(LoopContext{loopStart, forOuterDepth, cur().activeFinallyBlocks.size(), {}});
        compileBlock(forStmt->body.get());
        endScope(forStmt->span);
        emitLoop(loopStart, forStmt->span);
        patchJump(exitJump, forStmt->span);

        for (size_t bj : cur().loops.back().breakJumps) {
            patchJump(bj, forStmt->span);
        }
        cur().loops.pop_back();
        endScope(forStmt->span);
    } else if (auto* defStmt = dynamic_cast<const DefStmt*>(stmt)) {
        if (cur().scopeDepth == 0) {
            compileFunction(defStmt->name, defStmt->params, defStmt->body.get(), defStmt->span);
            emitOpU16(OpCode::OP_DEFINE_GLOBAL, makeStringConst(defStmt->name), defStmt->span);
            emitByte(0, defStmt->span);
        } else {
            // Reserve local slot first so recursive local functions can capture themselves
            emitOp(OpCode::OP_NULL, defStmt->span);
            addLocal(defStmt->name, false);
            uint16_t slot = static_cast<uint16_t>(cur().locals.size() - 1);
            compileFunction(defStmt->name, defStmt->params, defStmt->body.get(), defStmt->span);
            emitOpU16(OpCode::OP_SET_LOCAL, slot, defStmt->span);
            emitOp(OpCode::OP_POP, defStmt->span);
        }
    } else if (auto* structStmt = dynamic_cast<const StructStmt*>(stmt)) {
        StructProto sp;
        sp.name = structStmt->name;
        sp.fields = structStmt->fields;
        for (const auto& m : structStmt->methods) {
            compileFunction(m->name, m->params, m->body.get(), m->span, true);
            emitOp(OpCode::OP_POP, m->span); // method closure prototype is referenced by index
            sp.methods.emplace_back(m->name, static_cast<uint16_t>(module_.protos.size() - 1));
        }
        uint16_t stIdx = static_cast<uint16_t>(module_.structs.size());
        module_.structs.push_back(std::move(sp));
        emitOpU16(OpCode::OP_STRUCT, stIdx, structStmt->span);
        if (cur().scopeDepth == 0) {
            emitOpU16(OpCode::OP_DEFINE_GLOBAL, makeStringConst(structStmt->name), structStmt->span);
            emitByte(0, structStmt->span);
        } else {
            addLocal(structStmt->name, false);
        }
    } else if (auto* retStmt = dynamic_cast<const ReturnStmt*>(stmt)) {
        if (retStmt->value) {
            compileExpr(retStmt->value.get());
        } else {
            emitOp(OpCode::OP_NULL, retStmt->span);
        }
        emitOp(OpCode::OP_RETURN, retStmt->span);
    } else if (auto* brkStmt = dynamic_cast<const BreakStmt*>(stmt)) {
        const auto& loop = cur().loops.back();
        for (size_t ti = cur().activeFinallyBlocks.size(); ti > loop.tryDepth; --ti) {
            emitOp(OpCode::OP_POP_TRY, brkStmt->span);
            if (cur().activeFinallyBlocks[ti - 1]) {
                compileBlock(cur().activeFinallyBlocks[ti - 1]);
            }
        }
        for (int i = static_cast<int>(cur().locals.size()) - 1;
             i >= 0 && cur().locals[static_cast<size_t>(i)].depth > loop.scopeDepth; --i) {
            emitOp(cur().locals[static_cast<size_t>(i)].isCaptured ? OpCode::OP_CLOSE_UPVALUE : OpCode::OP_POP,
                   brkStmt->span);
        }
        size_t j = emitJump(OpCode::OP_JUMP, brkStmt->span);
        cur().loops.back().breakJumps.push_back(j);
    } else if (auto* contStmt = dynamic_cast<const ContinueStmt*>(stmt)) {
        const auto& loop = cur().loops.back();
        for (size_t ti = cur().activeFinallyBlocks.size(); ti > loop.tryDepth; --ti) {
            emitOp(OpCode::OP_POP_TRY, contStmt->span);
            if (cur().activeFinallyBlocks[ti - 1]) {
                compileBlock(cur().activeFinallyBlocks[ti - 1]);
            }
        }
        for (int i = static_cast<int>(cur().locals.size()) - 1;
             i >= 0 && cur().locals[static_cast<size_t>(i)].depth > loop.scopeDepth; --i) {
            emitOp(cur().locals[static_cast<size_t>(i)].isCaptured ? OpCode::OP_CLOSE_UPVALUE : OpCode::OP_POP,
                   contStmt->span);
        }
        emitLoop(loop.continueTarget, contStmt->span);
    } else if (auto* throwStmt = dynamic_cast<const ThrowStmt*>(stmt)) {
        compileExpr(throwStmt->value.get());
        emitOp(OpCode::OP_THROW, throwStmt->span);
    } else if (auto* tryStmt = dynamic_cast<const TryStmt*>(stmt)) {
        size_t pushTryPos = chunk().code.size();
        emitOp(OpCode::OP_PUSH_TRY, tryStmt->span);
        emitByte(0xFF, tryStmt->span);
        emitByte(0xFF, tryStmt->span);
        emitByte(0xFF, tryStmt->span);
        emitByte(0xFF, tryStmt->span);

        cur().activeFinallyBlocks.push_back(tryStmt->finallyBlock.get());
        compileBlock(tryStmt->tryBlock.get());
        cur().activeFinallyBlocks.pop_back();

        emitOp(OpCode::OP_POP_TRY, tryStmt->span);
        size_t afterTryJump = emitJump(OpCode::OP_JUMP, tryStmt->span);

        uint16_t catchIp = 0xFFFF;
        size_t catchPushFinPos = 0;
        if (tryStmt->catchBlock) {
            catchIp = static_cast<uint16_t>(chunk().code.size());
            if (tryStmt->finallyBlock) {
                catchPushFinPos = chunk().code.size();
                emitOp(OpCode::OP_PUSH_TRY, tryStmt->catchBlock->span);
                emitByte(0xFF, tryStmt->catchBlock->span);
                emitByte(0xFF, tryStmt->catchBlock->span);
                emitByte(0xFF, tryStmt->catchBlock->span);
                emitByte(0xFF, tryStmt->catchBlock->span);
                cur().activeFinallyBlocks.push_back(tryStmt->finallyBlock.get());
            }
            beginScope();
            if (!tryStmt->catchVar.empty()) {
                addLocal(tryStmt->catchVar, false);
            } else {
                emitOp(OpCode::OP_POP, tryStmt->catchBlock->span);
            }
            for (const auto& s : tryStmt->catchBlock->statements) {
                compileStmt(s.get());
            }
            endScope(tryStmt->catchBlock->span);
            if (tryStmt->finallyBlock) {
                cur().activeFinallyBlocks.pop_back();
                emitOp(OpCode::OP_POP_TRY, tryStmt->catchBlock->span);
            }
        }
        patchJump(afterTryJump, tryStmt->span);

        uint16_t finallyIp = 0xFFFF;
        if (tryStmt->finallyBlock) {
            finallyIp = static_cast<uint16_t>(chunk().code.size());
            compileBlock(tryStmt->finallyBlock.get());
            emitOp(OpCode::OP_END_FINALLY, tryStmt->finallyBlock->span);
        }

        chunk().code[pushTryPos + 1] = static_cast<uint8_t>(catchIp & 0xFF);
        chunk().code[pushTryPos + 2] = static_cast<uint8_t>((catchIp >> 8) & 0xFF);
        chunk().code[pushTryPos + 3] = static_cast<uint8_t>(finallyIp & 0xFF);
        chunk().code[pushTryPos + 4] = static_cast<uint8_t>((finallyIp >> 8) & 0xFF);
        if (tryStmt->catchBlock && tryStmt->finallyBlock) {
            chunk().code[catchPushFinPos + 3] = static_cast<uint8_t>(finallyIp & 0xFF);
            chunk().code[catchPushFinPos + 4] = static_cast<uint8_t>((finallyIp >> 8) & 0xFF);
        }
    } else if (auto* impStmt = dynamic_cast<const ImportStmt*>(stmt)) {
        uint16_t pIdx = makeStringConst(impStmt->path);
        uint16_t aIdx = makeStringConst(impStmt->alias);
        emitOp(OpCode::OP_IMPORT, impStmt->span);
        chunk().writeUint16(pIdx, impStmt->span);
        chunk().writeUint16(aIdx, impStmt->span);
    } else if (auto* expStmt = dynamic_cast<const ExportStmt*>(stmt)) {
        if (expStmt->decl) compileStmt(expStmt->decl.get());
        emitOpU16(OpCode::OP_EXPORT, makeStringConst(expStmt->symbolName), expStmt->span);
    }
}

void BytecodeCompiler::emitConstantValue(const Value& val, const SourceSpan& span) {
    if (val.isNull()) {
        emitOp(OpCode::OP_NULL, span);
    } else if (val.isBool()) {
        emitOp(val.asBool() ? OpCode::OP_TRUE : OpCode::OP_FALSE, span);
    } else {
        emitOpU16(OpCode::OP_CONSTANT, chunk().addConstant(val), span);
    }
}

bool BytecodeCompiler::tryEvalPureLiteral(const Expr* expr, Value& outVal) const {
    if (!expr) return false;
    if (auto* lit = dynamic_cast<const LiteralExpr*>(expr)) {
        if (std::holds_alternative<std::monostate>(lit->value)) { outVal = Value(); return true; }
        if (auto* bv = std::get_if<bool>(&lit->value)) { outVal = Value(*bv); return true; }
        if (auto* iv = std::get_if<int64_t>(&lit->value)) { outVal = Value(*iv); return true; }
        if (auto* sv = std::get_if<std::string>(&lit->value)) { outVal = Value(*sv); return true; }
        return false;
    }
    if (auto* grp = dynamic_cast<const GroupingExpr*>(expr)) {
        return tryEvalPureLiteral(grp->inner.get(), outVal);
    }
    if (auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
        Value opv;
        if (!tryEvalPureLiteral(un->operand.get(), opv)) return false;
        if (un->op == "!") {
            if (!opv.isBool()) return false;
            outVal = Value(!opv.asBool());
            return true;
        }
        if (un->op == "-") {
            if (!opv.isInt() || opv.asInt() == std::numeric_limits<int64_t>::min()) return false;
            outVal = Value(-opv.asInt());
            return true;
        }
        if (un->op == "+") {
            if (!opv.isInt()) return false;
            outVal = opv;
            return true;
        }
        return false;
    }
    if (auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
        Value lv, rv;
        if (!tryEvalPureLiteral(bin->left.get(), lv) || !tryEvalPureLiteral(bin->right.get(), rv)) {
            return false;
        }
        if (lv.isInt() && rv.isInt()) {
            int64_t a = lv.asInt(), b = rv.asInt();
            if (bin->op == "+" && ((b > 0 && a <= std::numeric_limits<int64_t>::max() - b) ||
                                   (b <= 0 && a >= std::numeric_limits<int64_t>::min() - b))) {
                outVal = Value(a + b);
                return true;
            }
            if (bin->op == "-" && ((b < 0 && a <= std::numeric_limits<int64_t>::max() + b) ||
                                   (b >= 0 && a >= std::numeric_limits<int64_t>::min() + b))) {
                outVal = Value(a - b);
                return true;
            }
            if (bin->op == "*" && (a == 0 || b == 0 ||
                                   (a > 0 && b > 0 && a <= std::numeric_limits<int64_t>::max() / b))) {
                outVal = Value(a * b);
                return true;
            }
            if (bin->op == "<") { outVal = Value(a < b); return true; }
            if (bin->op == "<=") { outVal = Value(a <= b); return true; }
            if (bin->op == ">") { outVal = Value(a > b); return true; }
            if (bin->op == ">=") { outVal = Value(a >= b); return true; }
            if (bin->op == "==") { outVal = Value(a == b); return true; }
            if (bin->op == "!=") { outVal = Value(a != b); return true; }
        } else if (lv.isString() && rv.isString()) {
            if (bin->op == "+") { outVal = Value(lv.asString() + rv.asString()); return true; }
            if (bin->op == "==") { outVal = Value(lv.asString() == rv.asString()); return true; }
            if (bin->op == "!=") { outVal = Value(lv.asString() != rv.asString()); return true; }
            if (bin->op == "<") { outVal = Value(lv.asString() < rv.asString()); return true; }
            if (bin->op == "<=") { outVal = Value(lv.asString() <= rv.asString()); return true; }
            if (bin->op == ">") { outVal = Value(lv.asString() > rv.asString()); return true; }
            if (bin->op == ">=") { outVal = Value(lv.asString() >= rv.asString()); return true; }
        } else if (lv.isBool() && rv.isBool()) {
            if (bin->op == "==") { outVal = Value(lv.asBool() == rv.asBool()); return true; }
            if (bin->op == "!=") { outVal = Value(lv.asBool() != rv.asBool()); return true; }
        }
    }
    return false;
}

bool BytecodeCompiler::tryConstantFold(const Expr* expr) {
    if (optLevel_ < OptimizationLevel::O1) return false;
    if (dynamic_cast<const LiteralExpr*>(expr)) return false;
    Value folded;
    if (!tryEvalPureLiteral(expr, folded)) return false;
    emitConstantValue(folded, expr->span);
    stats_.constantFolds++;
    return true;
}

void BytecodeCompiler::compileExpr(const Expr* expr) {
    if (!expr) return;
    if (tryConstantFold(expr)) return;

    if (auto* lit = dynamic_cast<const LiteralExpr*>(expr)) {
        if (std::holds_alternative<std::monostate>(lit->value)) {
            emitOp(OpCode::OP_NULL, lit->span);
        } else if (auto* bv = std::get_if<bool>(&lit->value)) {
            emitOp(*bv ? OpCode::OP_TRUE : OpCode::OP_FALSE, lit->span);
        } else if (auto* iv = std::get_if<int64_t>(&lit->value)) {
            emitOpU16(OpCode::OP_CONSTANT, chunk().addConstant(Value(*iv)), lit->span);
        } else if (auto* dv = std::get_if<double>(&lit->value)) {
            emitOpU16(OpCode::OP_CONSTANT, chunk().addConstant(Value(*dv)), lit->span);
        } else if (auto* sv = std::get_if<std::string>(&lit->value)) {
            emitOpU16(OpCode::OP_CONSTANT, chunk().addConstant(Value(*sv)), lit->span);
        }
    } else if (auto* id = dynamic_cast<const IdentifierExpr*>(expr)) {
        int local = resolveLocal(states_.size() - 1, id->name);
        if (local != -1) {
            const auto& loc = cur().locals[static_cast<size_t>(local)];
            if (optLevel_ >= OptimizationLevel::O1 && loc.isConst && loc.hasConstVal && !loc.isCaptured) {
                emitConstantValue(loc.constVal, id->span);
                stats_.constPropagations++;
            } else {
                emitOpU16(OpCode::OP_GET_LOCAL, static_cast<uint16_t>(local), id->span);
            }
        } else {
            int upv = resolveUpvalue(states_.size() - 1, id->name);
            if (upv != -1) {
                emitOpU16(OpCode::OP_GET_UPVALUE, static_cast<uint16_t>(upv), id->span);
            } else {
                emitOpU16(OpCode::OP_GET_GLOBAL, makeStringConst(id->name), id->span);
            }
        }
    } else if (auto* th = dynamic_cast<const ThisExpr*>(expr)) {
        int local = resolveLocal(states_.size() - 1, "this");
        if (local != -1) {
            emitOpU16(OpCode::OP_GET_LOCAL, static_cast<uint16_t>(local), th->span);
        } else {
            int upv = resolveUpvalue(states_.size() - 1, "this");
            if (upv != -1) {
                emitOpU16(OpCode::OP_GET_UPVALUE, static_cast<uint16_t>(upv), th->span);
            } else {
                emitOpU16(OpCode::OP_GET_GLOBAL, makeStringConst("this"), th->span);
            }
        }
    } else if (auto* grp = dynamic_cast<const GroupingExpr*>(expr)) {
        compileExpr(grp->inner.get());
    } else if (auto* un = dynamic_cast<const UnaryExpr*>(expr)) {
        compileExpr(un->operand.get());
        if (un->op == "-") emitOp(OpCode::OP_NEG, un->span);
        else if (un->op == "+") emitOp(OpCode::OP_POS, un->span);
        else if (un->op == "!") emitOp(OpCode::OP_NOT, un->span);
    } else if (auto* bin = dynamic_cast<const BinaryExpr*>(expr)) {
        compileExpr(bin->left.get());
        compileExpr(bin->right.get());
        if (bin->op == "+") emitOp(OpCode::OP_ADD, bin->span);
        else if (bin->op == "-") emitOp(OpCode::OP_SUB, bin->span);
        else if (bin->op == "*") emitOp(OpCode::OP_MUL, bin->span);
        else if (bin->op == "/") emitOp(OpCode::OP_DIV, bin->span);
        else if (bin->op == "%") emitOp(OpCode::OP_MOD, bin->span);
        else if (bin->op == "==") emitOp(OpCode::OP_EQ, bin->span);
        else if (bin->op == "!=") emitOp(OpCode::OP_NEQ, bin->span);
        else if (bin->op == "<") emitOp(OpCode::OP_LT, bin->span);
        else if (bin->op == "<=") emitOp(OpCode::OP_LE, bin->span);
        else if (bin->op == ">") emitOp(OpCode::OP_GT, bin->span);
        else if (bin->op == ">=") emitOp(OpCode::OP_GE, bin->span);
        else if (bin->op == "in") emitOp(OpCode::OP_IN, bin->span);
    } else if (auto* log = dynamic_cast<const LogicalExpr*>(expr)) {
        compileExpr(log->left.get());
        if (log->op == "&&") {
            size_t endJump = emitJump(OpCode::OP_JUMP_IF_FALSE_KEEP, log->span);
            emitOp(OpCode::OP_POP, log->span);
            compileExpr(log->right.get());
            patchJump(endJump, log->span);
        } else {
            size_t endJump = emitJump(OpCode::OP_JUMP_IF_TRUE_KEEP, log->span);
            emitOp(OpCode::OP_POP, log->span);
            compileExpr(log->right.get());
            patchJump(endJump, log->span);
        }
        // Normalize result to bool to match tree-walk logical semantics
        emitOp(OpCode::OP_NOT, log->span);
        emitOp(OpCode::OP_NOT, log->span);
    } else if (auto* assign = dynamic_cast<const AssignExpr*>(expr)) {
        auto emitCompound = [&](const std::string& op) {
            if (op == "+=") emitOp(OpCode::OP_ADD, assign->span);
            else if (op == "-=") emitOp(OpCode::OP_SUB, assign->span);
            else if (op == "*=") emitOp(OpCode::OP_MUL, assign->span);
            else if (op == "/=") emitOp(OpCode::OP_DIV, assign->span);
            else if (op == "%=") emitOp(OpCode::OP_MOD, assign->span);
        };

        if (auto* id = dynamic_cast<const IdentifierExpr*>(assign->target.get())) {
            bool isConst = false;
            int local = resolveLocal(states_.size() - 1, id->name, &isConst);
            if (local != -1) {
                if (isConst) {
                    throw DragonError(ErrorCategory::Runtime, assign->span,
                                      "Cannot reassign constant '" + id->name + "'");
                }
                if (assign->op != "=") {
                    emitOpU16(OpCode::OP_GET_LOCAL, static_cast<uint16_t>(local), assign->span);
                    compileExpr(assign->value.get());
                    emitCompound(assign->op);
                } else {
                    compileExpr(assign->value.get());
                }
                emitOpU16(OpCode::OP_SET_LOCAL, static_cast<uint16_t>(local), assign->span);
            } else {
                int upv = resolveUpvalue(states_.size() - 1, id->name, &isConst);
                if (upv != -1) {
                    if (isConst) {
                        throw DragonError(ErrorCategory::Runtime, assign->span,
                                          "Cannot reassign constant '" + id->name + "'");
                    }
                    if (assign->op != "=") {
                        emitOpU16(OpCode::OP_GET_UPVALUE, static_cast<uint16_t>(upv), assign->span);
                        compileExpr(assign->value.get());
                        emitCompound(assign->op);
                    } else {
                        compileExpr(assign->value.get());
                    }
                    emitOpU16(OpCode::OP_SET_UPVALUE, static_cast<uint16_t>(upv), assign->span);
                } else {
                    uint16_t gIdx = makeStringConst(id->name);
                    if (assign->op != "=") {
                        emitOpU16(OpCode::OP_GET_GLOBAL, gIdx, assign->span);
                        compileExpr(assign->value.get());
                        emitCompound(assign->op);
                    } else {
                        compileExpr(assign->value.get());
                    }
                    emitOpU16(OpCode::OP_SET_GLOBAL, gIdx, assign->span);
                }
            }
        } else if (auto* idx = dynamic_cast<const IndexExpr*>(assign->target.get())) {
            compileExpr(idx->object.get());
            compileExpr(idx->index.get());
            if (assign->op != "=") {
                compileExpr(idx->object.get());
                compileExpr(idx->index.get());
                emitOp(OpCode::OP_GET_INDEX, assign->span);
                compileExpr(assign->value.get());
                emitCompound(assign->op);
            } else {
                compileExpr(assign->value.get());
            }
            emitOp(OpCode::OP_SET_INDEX, assign->span);
        } else if (auto* mem = dynamic_cast<const MemberExpr*>(assign->target.get())) {
            compileExpr(mem->object.get());
            uint16_t mIdx = makeStringConst(mem->member);
            if (assign->op != "=") {
                compileExpr(mem->object.get());
                emitOpU16(OpCode::OP_GET_MEMBER, mIdx, assign->span);
                compileExpr(assign->value.get());
                emitCompound(assign->op);
            } else {
                compileExpr(assign->value.get());
            }
            emitOpU16(OpCode::OP_SET_MEMBER, mIdx, assign->span);
        }
    } else if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
        compileExpr(call->callee.get());
        for (const auto& a : call->args) {
            compileExpr(a.get());
        }
        emitOp(OpCode::OP_CALL, call->span);
        emitByte(static_cast<uint8_t>(call->args.size()), call->span);
    } else if (auto* list = dynamic_cast<const ListExpr*>(expr)) {
        for (const auto& el : list->elements) {
            compileExpr(el.get());
        }
        emitOpU16(OpCode::OP_BUILD_LIST, static_cast<uint16_t>(list->elements.size()), list->span);
    } else if (auto* map = dynamic_cast<const MapExpr*>(expr)) {
        for (const auto& kv : map->entries) {
            compileExpr(kv.first.get());
            compileExpr(kv.second.get());
        }
        emitOpU16(OpCode::OP_BUILD_MAP, static_cast<uint16_t>(map->entries.size()), map->span);
    } else if (auto* idx = dynamic_cast<const IndexExpr*>(expr)) {
        compileExpr(idx->object.get());
        compileExpr(idx->index.get());
        emitOp(OpCode::OP_GET_INDEX, idx->span);
    } else if (auto* sl = dynamic_cast<const SliceExpr*>(expr)) {
        compileExpr(sl->object.get());
        uint8_t flags = 0;
        if (sl->start) {
            flags |= 1;
            compileExpr(sl->start.get());
        }
        if (sl->end) {
            flags |= 2;
            compileExpr(sl->end.get());
        }
        emitOp(OpCode::OP_SLICE, sl->span);
        emitByte(flags, sl->span);
    } else if (auto* mem = dynamic_cast<const MemberExpr*>(expr)) {
        compileExpr(mem->object.get());
        emitOpU16(OpCode::OP_GET_MEMBER, makeStringConst(mem->member), mem->span);
    } else if (auto* fn = dynamic_cast<const FnExpr*>(expr)) {
        compileFunction("<lambda>", fn->params, fn->body.get(), fn->span);
    } else if (auto* interp = dynamic_cast<const InterpStringExpr*>(expr)) {
        size_t count = 0;
        for (size_t i = 0; i < interp->exprs.size(); ++i) {
            emitOpU16(OpCode::OP_CONSTANT, chunk().addConstant(Value(interp->literals[i])), interp->span);
            compileExpr(interp->exprs[i].get());
            count += 2;
        }
        emitOpU16(OpCode::OP_CONSTANT, chunk().addConstant(Value(interp->literals.back())), interp->span);
        count += 1;
        emitOpU16(OpCode::OP_INTERP, static_cast<uint16_t>(count), interp->span);
    }
}

} // namespace dragon
