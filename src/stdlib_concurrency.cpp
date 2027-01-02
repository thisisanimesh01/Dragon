#include "stdlib_concurrency.h"

#include "interpreter.h"
#include "stdlib_modules.h"
#include "vm.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

namespace dragon {

namespace {

constexpr size_t kMaxWorkers = 4;
constexpr size_t kMaxTotalTasks = 256;
constexpr size_t kMaxPendingTasks = 128;
constexpr size_t kMaxChannels = 256;
constexpr size_t kMaxChannelCapacity = 4096;
constexpr size_t kMaxTotalBufferedBytes = 32ULL * 1024ULL * 1024ULL;
constexpr int64_t kDefaultWaitTimeoutMs = 30000;
constexpr int64_t kMaxWaitTimeoutMs = 60000;

constexpr size_t kMaxTransferDepth = 64;
constexpr size_t kMaxTransferNodes = 100000;
constexpr size_t kMaxTransferBytes = 4ULL * 1024ULL * 1024ULL;

template <typename Fn>
void addConcFn(const ModulePtr& mod, const std::string& name, size_t minA, size_t maxA, Fn&& fn) {
    mod->exports[name] = Value(std::make_shared<BuiltinFunction>(name, minA, maxA, std::forward<Fn>(fn)));
}

// -------------------- Transferable Value (Deep-Copied Isolation) --------------------

struct TransferValue;
using TransferList = std::vector<TransferValue>;
using TransferKey = std::variant<std::monostate, int64_t, bool, std::string>;
using TransferMap = std::vector<std::pair<TransferKey, TransferValue>>;

struct TransferValue {
    std::variant<std::monostate, bool, int64_t, double, std::string, TransferList, TransferMap> data;
    size_t byteSize = 0;
};

struct TransferBudget {
    size_t nodes = 0;
    size_t bytes = 0;
    std::unordered_set<const void*> visiting;
};

TransferValue toTransferImpl(const Value& v, size_t depth, TransferBudget& budget, const char* fnName, const SourceSpan& sp) {
    if (depth > kMaxTransferDepth) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() transferable value exceeds max nesting depth (64)");
    }
    if (++budget.nodes > kMaxTransferNodes) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() transferable value exceeds max node limit (100000)");
    }

    if (v.isNull()) return TransferValue{std::monostate{}};
    if (v.isBool()) return TransferValue{v.asBool()};
    if (v.isInt()) return TransferValue{v.asInt()};
    if (v.isFloat()) return TransferValue{v.asFloat()};
    if (v.isString()) {
        const auto& s = v.asString();
        budget.bytes += s.size();
        if (budget.bytes > kMaxTransferBytes) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() transferable payload exceeds 4 MiB limit");
        }
        return TransferValue{s};
    }
    if (v.isList()) {
        const void* ptr = v.asList().get();
        if (!budget.visiting.insert(ptr).second) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() cannot transfer cyclic list");
        }
        const auto& vec = *v.asList();
        TransferList out;
        out.reserve(vec.size());
        for (const auto& el : vec) {
            out.push_back(toTransferImpl(el, depth + 1, budget, fnName, sp));
        }
        budget.visiting.erase(ptr);
        return TransferValue{std::move(out)};
    }
    if (v.isMap()) {
        const void* ptr = v.asMap().get();
        if (!budget.visiting.insert(ptr).second) {
            throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() cannot transfer cyclic map");
        }
        const auto& entries = v.asMap()->entries;
        TransferMap out;
        out.reserve(entries.size());
        for (const auto& kv : entries) {
            TransferKey tk;
            if (std::holds_alternative<std::monostate>(kv.first)) {
                tk = std::monostate{};
            } else if (auto* iv = std::get_if<int64_t>(&kv.first)) {
                tk = *iv;
            } else if (auto* bv = std::get_if<bool>(&kv.first)) {
                tk = *bv;
            } else {
                const auto& ks = std::get<std::string>(kv.first);
                budget.bytes += ks.size();
                if (budget.bytes > kMaxTransferBytes) {
                    throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() transferable payload exceeds 4 MiB limit");
                }
                tk = ks;
            }
            out.emplace_back(std::move(tk), toTransferImpl(kv.second, depth + 1, budget, fnName, sp));
        }
        budget.visiting.erase(ptr);
        return TransferValue{std::move(out)};
    }

    throw DragonError(ErrorCategory::Runtime, sp,
                      std::string(fnName) + "() cannot transfer value of type '" + v.typeName() + "' across task boundaries");
}

TransferValue toTransferValue(const Value& v, const char* fnName, const SourceSpan& sp) {
    TransferBudget budget;
    TransferValue tv = toTransferImpl(v, 0, budget, fnName, sp);
    tv.byteSize = budget.bytes + budget.nodes * 16;
    return tv;
}

Value fromTransferValue(const TransferValue& tv) {
    if (std::holds_alternative<std::monostate>(tv.data)) return Value();
    if (auto* bv = std::get_if<bool>(&tv.data)) return Value(*bv);
    if (auto* iv = std::get_if<int64_t>(&tv.data)) return Value(*iv);
    if (auto* dv = std::get_if<double>(&tv.data)) return Value(*dv);
    if (auto* sv = std::get_if<std::string>(&tv.data)) return Value(*sv);
    if (auto* lv = std::get_if<TransferList>(&tv.data)) {
        auto list = std::make_shared<std::vector<Value>>();
        list->reserve(lv->size());
        for (const auto& el : *lv) {
            list->push_back(fromTransferValue(el));
        }
        return Value(list);
    }
    const auto& mv = std::get<TransferMap>(tv.data);
    auto m = std::make_shared<MapData>();
    for (const auto& kv : mv) {
        MapKey mk;
        if (std::holds_alternative<std::monostate>(kv.first)) mk = std::monostate{};
        else if (auto* iv = std::get_if<int64_t>(&kv.first)) mk = *iv;
        else if (auto* bv = std::get_if<bool>(&kv.first)) mk = *bv;
        else mk = std::get<std::string>(kv.first);
        m->entries.emplace(std::move(mk), fromTransferValue(kv.second));
    }
    return Value(m);
}

// -------------------- Task & Channel Runtime --------------------

enum class TaskState { Pending, Running, Completed, Failed, Cancelled };

const char* taskStateName(TaskState st) {
    switch (st) {
        case TaskState::Pending: return "pending";
        case TaskState::Running: return "running";
        case TaskState::Completed: return "completed";
        case TaskState::Failed: return "failed";
        case TaskState::Cancelled: return "cancelled";
    }
    return "unknown";
}

struct TaskEntry {
    int64_t id = 0;
    std::string modPath;
    std::string exportName;
    std::vector<TransferValue> args;
    size_t argsBytes = 0;
    RuntimeConfig workerConfig; // holds inherited permissions, sandboxRoot, modulePaths, engine mode
    std::atomic<bool> cancelRequested{false};
    TaskState state = TaskState::Pending;
    bool awaited = false;
    TransferValue result;
    std::string errorMessage;
    std::mutex mu;
    std::condition_variable cv;
};

struct ChannelEntry {
    size_t capacity = 1;
    bool closed = false;
    std::deque<TransferValue> queue;
    std::mutex mu;
    std::condition_variable notEmptyCv;
    std::condition_variable notFullCv;
};

struct ConcurrencyRuntime : public std::enable_shared_from_this<ConcurrencyRuntime> {
    std::mutex poolMu;
    std::condition_variable poolCv;
    std::deque<std::shared_ptr<TaskEntry>> pendingQueue;
    std::unordered_map<int64_t, std::shared_ptr<TaskEntry>> tasks;
    std::unordered_map<int64_t, std::shared_ptr<ChannelEntry>> channels;
    std::vector<std::thread> workers;
    size_t maxWorkers = kMaxWorkers;
    std::atomic<size_t> totalBufferedBytes{0};
    int64_t nextTaskId = 1;
    int64_t nextChannelId = 1;
    bool shuttingDown = false;

    ~ConcurrencyRuntime() {
        shutdown();
    }

    void shutdown() {
        std::vector<std::shared_ptr<ChannelEntry>> chansCopy;
        {
            std::lock_guard<std::mutex> lk(poolMu);
            if (shuttingDown) return;
            shuttingDown = true;
            for (auto& kv : tasks) {
                kv.second->cancelRequested.store(true, std::memory_order_relaxed);
                std::lock_guard<std::mutex> tlk(kv.second->mu);
                if (kv.second->state == TaskState::Pending) {
                    kv.second->state = TaskState::Cancelled;
                    kv.second->cv.notify_all();
                }
            }
            pendingQueue.clear();
            for (auto& kv : channels) {
                chansCopy.push_back(kv.second);
            }
        }
        for (auto& ch : chansCopy) {
            std::lock_guard<std::mutex> clk(ch->mu);
            ch->closed = true;
            ch->notEmptyCv.notify_all();
            ch->notFullCv.notify_all();
        }
        poolCv.notify_all();
        for (auto& th : workers) {
            if (th.joinable()) th.join();
        }
        workers.clear();
    }

    bool tryReserveBytes(size_t n) {
        size_t cur = totalBufferedBytes.load(std::memory_order_relaxed);
        while (true) {
            if (cur + n > kMaxTotalBufferedBytes) return false;
            if (totalBufferedBytes.compare_exchange_weak(cur, cur + n, std::memory_order_relaxed)) return true;
        }
    }

    void releaseBytes(size_t n) {
        size_t cur = totalBufferedBytes.load(std::memory_order_relaxed);
        while (true) {
            size_t next = (cur >= n) ? (cur - n) : 0;
            if (totalBufferedBytes.compare_exchange_weak(cur, next, std::memory_order_relaxed)) return;
        }
    }

    void ensureWorker(const std::shared_ptr<ConcurrencyRuntime>& selfRef) {
        if (workers.size() < maxWorkers) {
            try {
                workers.emplace_back([selfRef]() { selfRef->workerLoop(); });
            } catch (const std::system_error&) {
                if (workers.empty()) throw;
            }
        }
    }

    void workerLoop() {
        while (true) {
            std::shared_ptr<TaskEntry> task;
            {
                std::unique_lock<std::mutex> lk(poolMu);
                poolCv.wait(lk, [&]() { return shuttingDown || !pendingQueue.empty(); });
                if (shuttingDown && pendingQueue.empty()) return;
                task = std::move(pendingQueue.front());
                pendingQueue.pop_front();
            }

            {
                std::lock_guard<std::mutex> tlk(task->mu);
                if (task->state == TaskState::Cancelled || task->cancelRequested.load(std::memory_order_relaxed)) {
                    task->state = TaskState::Cancelled;
                    task->cv.notify_all();
                    continue;
                }
                task->state = TaskState::Running;
            }

            TransferValue res;
            std::string errMsg;
            bool failed = false;
            bool cancelled = false;

            try {
                RuntimeConfig cfg = task->workerConfig;
                cfg.concurrencyState = shared_from_this();
                cfg.cancelFlag = &task->cancelRequested;
                SourceSpan sp;

                if (cfg.useVmEngine) {
                    DragonVM vm(cfg);
                    vm.setOptimizationLevel(static_cast<OptimizationLevel>(cfg.vmOptLevel));
                    std::vector<Value> argVals;
                    argVals.reserve(task->args.size());
                    for (const auto& a : task->args) argVals.push_back(fromTransferValue(a));
                    Value outVal = vm.callModuleExport(task->modPath, task->exportName, argVals, sp);
                    res = toTransferValue(outVal, "task.return", sp);
                } else {
                    Interpreter interp(cfg);
                    ModulePtr mod = interp.moduleLoader().loadModule(interp, task->modPath, "", sp);
                    auto it = mod->exports.find(task->exportName);
                    if (it == mod->exports.end()) {
                        throw DragonError(ErrorCategory::Runtime, sp,
                                          "Module '" + task->modPath + "' does not export '" + task->exportName + "'");
                    }
                    if (!it->second.isCallable()) {
                        throw DragonError(ErrorCategory::Runtime, sp,
                                          "Export '" + task->exportName + "' in '" + task->modPath + "' is not callable");
                    }
                    auto fn = it->second.asCallable();
                    if (task->args.size() < fn->minArity() || task->args.size() > fn->maxArity()) {
                        throw DragonError(ErrorCategory::Runtime, sp,
                                          "Function '" + task->exportName + "' arity mismatch");
                    }
                    std::vector<Value> argVals;
                    argVals.reserve(task->args.size());
                    for (const auto& a : task->args) argVals.push_back(fromTransferValue(a));
                    Value outVal = fn->call(interp, argVals, sp);
                    res = toTransferValue(outVal, "task.return", sp);
                }
            } catch (const DragonError& e) {
                if (task->cancelRequested.load(std::memory_order_relaxed)) {
                    cancelled = true;
                } else {
                    failed = true;
                    errMsg = e.what();
                }
            } catch (const std::exception& e) {
                failed = true;
                errMsg = e.what();
            } catch (...) {
                failed = true;
                errMsg = "Uncaught throw in worker task";
            }

            {
                std::lock_guard<std::mutex> tlk(task->mu);
                if (cancelled || task->cancelRequested.load(std::memory_order_relaxed)) {
                    task->state = TaskState::Cancelled;
                } else if (failed) {
                    task->state = TaskState::Failed;
                    task->errorMessage = std::move(errMsg);
                } else {
                    if (tryReserveBytes(res.byteSize)) {
                        task->state = TaskState::Completed;
                        task->result = std::move(res);
                    } else {
                        task->state = TaskState::Failed;
                        task->errorMessage = "Concurrency aggregate buffered memory limit (32 MiB) exceeded";
                    }
                }
                releaseBytes(task->argsBytes);
                task->argsBytes = 0;
                task->args.clear();
                task->cv.notify_all();
            }
        }
    }
};

std::shared_ptr<ConcurrencyRuntime> getConcurrencyRuntime(Interpreter& interp) {
    auto& slot = const_cast<RuntimeConfig&>(interp.config()).concurrencyState;
    if (!slot) {
        auto rt = std::make_shared<ConcurrencyRuntime>();
        size_t mw = interp.config().maxWorkers;
        rt->maxWorkers = (mw >= 1 && mw <= 8) ? mw : kMaxWorkers;
        slot = rt;
    }
    return std::static_pointer_cast<ConcurrencyRuntime>(slot);
}

int64_t parseConcTimeoutMs(const Value& v, const char* fnName, const SourceSpan& sp) {
    if (!v.isInt() || v.asInt() < 1 || v.asInt() > kMaxWaitTimeoutMs) {
        throw DragonError(ErrorCategory::Runtime, sp,
                          std::string(fnName) + "() timeout_ms must be int in 1.." + std::to_string(kMaxWaitTimeoutMs));
    }
    return v.asInt();
}

Value awaitSingleTask(const std::shared_ptr<ConcurrencyRuntime>& rt,
                      const std::shared_ptr<TaskEntry>& task,
                      int64_t timeoutMs,
                      const char* fnName,
                      const SourceSpan& sp) {
    std::unique_lock<std::mutex> lk(task->mu);
    auto isDone = [&]() {
        return task->state == TaskState::Completed ||
               task->state == TaskState::Failed ||
               task->state == TaskState::Cancelled;
    };
    if (!task->cv.wait_for(lk, std::chrono::milliseconds(timeoutMs), isDone)) {
        throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() timed out");
    }
    task->awaited = true;
    if (task->state == TaskState::Cancelled) {
        throw DragonError(ErrorCategory::Runtime, sp,
                          std::string(fnName) + "() task " + std::to_string(task->id) + " was cancelled");
    }
    if (task->state == TaskState::Failed) {
        throw DragonError(ErrorCategory::Runtime, sp,
                          "Task " + std::to_string(task->id) + " failed: " + task->errorMessage);
    }
    Value out = fromTransferValue(task->result);
    rt->releaseBytes(task->result.byteSize);
    task->result.byteSize = 0;
    task->result.data = std::monostate{};
    return out;
}

} // namespace

bool populateConcurrencyStdlibModule(Interpreter& interpreter,
                                     const std::string& name,
                                     const ModulePtr& mod,
                                     const SourceSpan& span) {
    (void)interpreter;
    (void)span;

    if (name == "std/task") {
        addConcFn(mod, "spawn", 2, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (interp.config().taskNestingDepth > 0) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "task.spawn() nested task spawning inside worker tasks is restricted to prevent deadlock");
            }
            if (!args[0].isString()) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "task.spawn() expects ('module::export', args_list); closures capturing interpreter state are not transferable");
            }
            if (!args[1].isList()) {
                throw DragonError(ErrorCategory::Runtime, sp, "task.spawn() second argument must be a list of transferable values");
            }
            const std::string& entry = args[0].asString();
            size_t sep = entry.rfind("::");
            if (sep == std::string::npos || sep == 0 || sep + 2 >= entry.size()) {
                throw DragonError(ErrorCategory::Runtime, sp, "task.spawn() entry must be 'module_path::export_name'");
            }
            std::string modPath = entry.substr(0, sep);
            std::string exportName = entry.substr(sep + 2);

            std::vector<TransferValue> tArgs;
            const auto& rawArgs = *args[1].asList();
            if (rawArgs.size() > 64) {
                throw DragonError(ErrorCategory::Runtime, sp, "task.spawn() argument list exceeds 64 limit");
            }
            size_t argsBytes = 0;
            tArgs.reserve(rawArgs.size());
            for (const auto& a : rawArgs) {
                tArgs.push_back(toTransferValue(a, "task.spawn", sp));
                argsBytes += tArgs.back().byteSize;
            }

            auto rt = getConcurrencyRuntime(interp);
            std::lock_guard<std::mutex> lk(rt->poolMu);
            if (rt->shuttingDown) {
                throw DragonError(ErrorCategory::Runtime, sp, "task.spawn() runtime is shutting down");
            }
            if (rt->tasks.size() >= kMaxTotalTasks) {
                // Prune already-awaited terminal tasks before rejecting
                for (auto it = rt->tasks.begin(); it != rt->tasks.end() && rt->tasks.size() >= kMaxTotalTasks;) {
                    bool canPrune = false;
                    {
                        std::lock_guard<std::mutex> tlk(it->second->mu);
                        canPrune = it->second->awaited &&
                                   (it->second->state == TaskState::Completed ||
                                    it->second->state == TaskState::Failed ||
                                    it->second->state == TaskState::Cancelled);
                    }
                    if (canPrune) {
                        it = rt->tasks.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
            if (rt->tasks.size() >= kMaxTotalTasks) {
                throw DragonError(ErrorCategory::Runtime, sp, "task.spawn() total task limit (256) exceeded");
            }
            if (rt->pendingQueue.size() >= kMaxPendingTasks) {
                throw DragonError(ErrorCategory::Runtime, sp, "task.spawn() pending queue limit (128) exceeded");
            }
            if (!rt->tryReserveBytes(argsBytes)) {
                throw DragonError(ErrorCategory::Runtime, sp, "task.spawn() aggregate buffered memory limit (32 MiB) exceeded");
            }

            auto task = std::make_shared<TaskEntry>();
            task->id = rt->nextTaskId++;
            task->modPath = std::move(modPath);
            task->exportName = std::move(exportName);
            task->args = std::move(tArgs);
            task->argsBytes = argsBytes;
            task->workerConfig = interp.config();
            task->workerConfig.concurrencyState.reset();
            task->workerConfig.taskNestingDepth = interp.config().taskNestingDepth + 1;
            task->workerConfig.cancelFlag = nullptr;

            rt->tasks[task->id] = task;
            rt->pendingQueue.push_back(task);
            rt->ensureWorker(rt);
            rt->poolCv.notify_one();
            return Value(task->id);
        });

        addConcFn(mod, "await", 1, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (interp.config().taskNestingDepth > 0) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "task.await() inside worker tasks is restricted to prevent worker-pool deadlock");
            }
            if (!args[0].isInt()) throw DragonError(ErrorCategory::Runtime, sp, "task.await() expects task id int");
            int64_t timeoutMs = (args.size() == 2) ? parseConcTimeoutMs(args[1], "task.await", sp) : kDefaultWaitTimeoutMs;
            auto rt = getConcurrencyRuntime(interp);
            std::shared_ptr<TaskEntry> task;
            {
                std::lock_guard<std::mutex> lk(rt->poolMu);
                auto it = rt->tasks.find(args[0].asInt());
                if (it == rt->tasks.end()) {
                    throw DragonError(ErrorCategory::Runtime, sp, "task.await() invalid task id");
                }
                task = it->second;
            }
            return awaitSingleTask(rt, task, timeoutMs, "task.await", sp);
        });

        addConcFn(mod, "await_all", 1, 2, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (interp.config().taskNestingDepth > 0) {
                throw DragonError(ErrorCategory::Runtime, sp,
                                  "task.await_all() inside worker tasks is restricted to prevent worker-pool deadlock");
            }
            if (!args[0].isList()) throw DragonError(ErrorCategory::Runtime, sp, "task.await_all() expects list of task ids");
            int64_t timeoutMs = (args.size() == 2) ? parseConcTimeoutMs(args[1], "task.await_all", sp) : kDefaultWaitTimeoutMs;
            auto rt = getConcurrencyRuntime(interp);
            std::vector<std::shared_ptr<TaskEntry>> taskObjs;
            {
                std::lock_guard<std::mutex> lk(rt->poolMu);
                for (const auto& idVal : *args[0].asList()) {
                    if (!idVal.isInt()) throw DragonError(ErrorCategory::Runtime, sp, "task.await_all() task ids must be ints");
                    auto it = rt->tasks.find(idVal.asInt());
                    if (it == rt->tasks.end()) throw DragonError(ErrorCategory::Runtime, sp, "task.await_all() invalid task id");
                    taskObjs.push_back(it->second);
                }
            }
            auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
            auto out = std::make_shared<std::vector<Value>>();
            out->reserve(taskObjs.size());
            for (const auto& t : taskObjs) {
                auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
                if (rem <= 0) throw DragonError(ErrorCategory::Runtime, sp, "task.await_all() timed out");
                out->push_back(awaitSingleTask(rt, t, rem, "task.await_all", sp));
            }
            return Value(out);
        });

        addConcFn(mod, "status", 1, 1, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt()) throw DragonError(ErrorCategory::Runtime, sp, "task.status() expects task id int");
            auto rt = getConcurrencyRuntime(interp);
            std::shared_ptr<TaskEntry> task;
            {
                std::lock_guard<std::mutex> lk(rt->poolMu);
                auto it = rt->tasks.find(args[0].asInt());
                if (it == rt->tasks.end()) throw DragonError(ErrorCategory::Runtime, sp, "task.status() invalid task id");
                task = it->second;
            }
            std::lock_guard<std::mutex> tlk(task->mu);
            return Value(std::string(taskStateName(task->state)));
        });

        addConcFn(mod, "cancel", 1, 1, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt()) throw DragonError(ErrorCategory::Runtime, sp, "task.cancel() expects task id int");
            auto rt = getConcurrencyRuntime(interp);
            std::shared_ptr<TaskEntry> task;
            std::vector<std::shared_ptr<ChannelEntry>> chansCopy;
            {
                std::lock_guard<std::mutex> lk(rt->poolMu);
                auto it = rt->tasks.find(args[0].asInt());
                if (it == rt->tasks.end()) throw DragonError(ErrorCategory::Runtime, sp, "task.cancel() invalid task id");
                task = it->second;
                for (auto& kv : rt->channels) chansCopy.push_back(kv.second);
            }
            bool changed = false;
            {
                std::lock_guard<std::mutex> tlk(task->mu);
                if (task->state == TaskState::Pending) {
                    task->cancelRequested.store(true, std::memory_order_relaxed);
                    task->state = TaskState::Cancelled;
                    task->cv.notify_all();
                    changed = true;
                } else if (task->state == TaskState::Running) {
                    task->cancelRequested.store(true, std::memory_order_relaxed);
                    changed = true;
                }
            }
            if (changed) {
                for (auto& ch : chansCopy) {
                    std::lock_guard<std::mutex> clk(ch->mu);
                    ch->notEmptyCv.notify_all();
                    ch->notFullCv.notify_all();
                }
            }
            return Value(changed);
        });

        addConcFn(mod, "is_cancelled", 0, 0, [](Interpreter& interp, const std::vector<Value>&, const SourceSpan&) -> Value {
            bool c = interp.config().cancelFlag && interp.config().cancelFlag->load(std::memory_order_relaxed);
            return Value(c);
        });
        return true;
    }

    if (name == "std/channel") {
        addConcFn(mod, "create", 1, 1, [](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            if (!args[0].isInt() || args[0].asInt() < 1 || static_cast<size_t>(args[0].asInt()) > kMaxChannelCapacity) {
                throw DragonError(ErrorCategory::Runtime, sp, "channel.create() capacity must be int in 1..4096");
            }
            auto rt = getConcurrencyRuntime(interp);
            std::lock_guard<std::mutex> lk(rt->poolMu);
            if (rt->channels.size() >= kMaxChannels) {
                throw DragonError(ErrorCategory::Runtime, sp, "channel.create() open channel limit (256) exceeded");
            }
            auto ch = std::make_shared<ChannelEntry>();
            ch->capacity = static_cast<size_t>(args[0].asInt());
            int64_t id = rt->nextChannelId++;
            rt->channels[id] = ch;
            return Value(id);
        });

        auto getChannel = [](Interpreter& interp, const Value& idVal, const char* fnName, const SourceSpan& sp) -> std::shared_ptr<ChannelEntry> {
            if (!idVal.isInt()) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() expects channel id int");
            auto rt = getConcurrencyRuntime(interp);
            std::lock_guard<std::mutex> lk(rt->poolMu);
            auto it = rt->channels.find(idVal.asInt());
            if (it == rt->channels.end()) throw DragonError(ErrorCategory::Runtime, sp, std::string(fnName) + "() invalid channel id");
            return it->second;
        };

        addConcFn(mod, "send", 2, 3, [getChannel](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto ch = getChannel(interp, args[0], "channel.send", sp);
            auto rt = getConcurrencyRuntime(interp);
            TransferValue tv = toTransferValue(args[1], "channel.send", sp);
            int64_t timeoutMs = (args.size() == 3) ? parseConcTimeoutMs(args[2], "channel.send", sp) : kDefaultWaitTimeoutMs;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

            std::unique_lock<std::mutex> lk(ch->mu);
            auto ready = [&]() {
                bool cancelled = interp.config().cancelFlag && interp.config().cancelFlag->load(std::memory_order_relaxed);
                return cancelled || ch->closed || ch->queue.size() < ch->capacity;
            };
            while (!ready()) {
                if (ch->notFullCv.wait_until(lk, deadline) == std::cv_status::timeout && !ready()) {
                    throw DragonError(ErrorCategory::Runtime, sp, "channel.send() timed out");
                }
            }
            if (interp.config().cancelFlag && interp.config().cancelFlag->load(std::memory_order_relaxed)) {
                throw DragonError(ErrorCategory::Runtime, sp, "Task cancelled");
            }
            if (ch->closed) {
                throw DragonError(ErrorCategory::Runtime, sp, "channel.send() on closed channel");
            }
            if (!rt->tryReserveBytes(tv.byteSize)) {
                throw DragonError(ErrorCategory::Runtime, sp, "channel.send() aggregate buffered memory limit (32 MiB) exceeded");
            }
            ch->queue.push_back(std::move(tv));
            ch->notEmptyCv.notify_one();
            return Value(true);
        });

        addConcFn(mod, "receive", 1, 2, [getChannel](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto ch = getChannel(interp, args[0], "channel.receive", sp);
            auto rt = getConcurrencyRuntime(interp);
            int64_t timeoutMs = (args.size() == 2) ? parseConcTimeoutMs(args[1], "channel.receive", sp) : kDefaultWaitTimeoutMs;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

            std::unique_lock<std::mutex> lk(ch->mu);
            auto ready = [&]() {
                bool cancelled = interp.config().cancelFlag && interp.config().cancelFlag->load(std::memory_order_relaxed);
                return cancelled || !ch->queue.empty() || ch->closed;
            };
            while (!ready()) {
                if (ch->notEmptyCv.wait_until(lk, deadline) == std::cv_status::timeout && !ready()) {
                    throw DragonError(ErrorCategory::Runtime, sp, "channel.receive() timed out");
                }
            }
            if (interp.config().cancelFlag && interp.config().cancelFlag->load(std::memory_order_relaxed)) {
                throw DragonError(ErrorCategory::Runtime, sp, "Task cancelled");
            }
            if (ch->queue.empty() && ch->closed) {
                throw DragonError(ErrorCategory::Runtime, sp, "channel.receive() on closed empty channel");
            }
            TransferValue tv = std::move(ch->queue.front());
            ch->queue.pop_front();
            rt->releaseBytes(tv.byteSize);
            ch->notFullCv.notify_one();
            return fromTransferValue(tv);
        });

        addConcFn(mod, "try_send", 2, 2, [getChannel](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto ch = getChannel(interp, args[0], "channel.try_send", sp);
            auto rt = getConcurrencyRuntime(interp);
            TransferValue tv = toTransferValue(args[1], "channel.try_send", sp);
            std::lock_guard<std::mutex> lk(ch->mu);
            if (ch->closed) throw DragonError(ErrorCategory::Runtime, sp, "channel.try_send() on closed channel");
            if (ch->queue.size() >= ch->capacity) return Value(false);
            if (!rt->tryReserveBytes(tv.byteSize)) {
                throw DragonError(ErrorCategory::Runtime, sp, "channel.try_send() aggregate buffered memory limit (32 MiB) exceeded");
            }
            ch->queue.push_back(std::move(tv));
            ch->notEmptyCv.notify_one();
            return Value(true);
        });

        addConcFn(mod, "try_receive", 1, 1, [getChannel](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto ch = getChannel(interp, args[0], "channel.try_receive", sp);
            auto rt = getConcurrencyRuntime(interp);
            auto m = std::make_shared<MapData>();
            std::lock_guard<std::mutex> lk(ch->mu);
            if (!ch->queue.empty()) {
                TransferValue tv = std::move(ch->queue.front());
                ch->queue.pop_front();
                rt->releaseBytes(tv.byteSize);
                ch->notFullCv.notify_one();
                m->entries[MapKey(std::string("ok"))] = Value(true);
                m->entries[MapKey(std::string("value"))] = fromTransferValue(tv);
                m->entries[MapKey(std::string("closed"))] = Value(ch->closed);
            } else {
                m->entries[MapKey(std::string("ok"))] = Value(false);
                m->entries[MapKey(std::string("value"))] = Value();
                m->entries[MapKey(std::string("closed"))] = Value(ch->closed);
            }
            return Value(m);
        });

        addConcFn(mod, "close", 1, 1, [getChannel](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto ch = getChannel(interp, args[0], "channel.close", sp);
            std::lock_guard<std::mutex> lk(ch->mu);
            bool changed = !ch->closed;
            ch->closed = true;
            ch->notEmptyCv.notify_all();
            ch->notFullCv.notify_all();
            return Value(changed);
        });

        addConcFn(mod, "is_closed", 1, 1, [getChannel](Interpreter& interp, const std::vector<Value>& args, const SourceSpan& sp) -> Value {
            auto ch = getChannel(interp, args[0], "channel.is_closed", sp);
            std::lock_guard<std::mutex> lk(ch->mu);
            return Value(ch->closed);
        });
        return true;
    }

    return false;
}

} // namespace dragon
