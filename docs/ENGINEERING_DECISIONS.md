# Dragon Engineering Decisions

## ADR-001: C++17 Standard Preservation
- **Decision**: Keep C++17 (`CMAKE_CXX_STANDARD 17`) across all core, VM, GC, and tooling targets.
- **Rationale**: C++17 provides `std::variant`, `std::optional`, `std::string_view`, and `std::filesystem` with universal support across macOS AppleClang, Linux GCC, and Linux Clang without requiring C++20/23 toolchain upgrades.

## ADR-002: Dual-Engine Architecture (Tree-Walk Reference + Stack Bytecode VM)
- **Decision**: Preserve the AST tree-walk interpreter as the reference implementation (`--engine=tree`, default until VM achieves 100% parity) alongside the new bytecode compiler and stack-based VM (`--engine=vm`).
- **Rationale**: Differential testing between both engines catches semantic drift immediately and ensures zero regression for existing `.drn` programs.

## ADR-003: Tracing Mark-and-Sweep GC for Heap Objects
- **Decision**: Replace ad-hoc `shared_ptr` cycle-breaking with an explicit tracing mark-and-sweep collector for heap-allocated `GcObject`s (Lists, Maps, Struct instances, Closures, Environments, Modules) while keeping value semantics for `Null`, `Int`, `Float`, `Bool`, and small/immutable `String`s.
- **Rationale**: Eliminates reference-cycle leaks (cyclic lists, mutual closures, self-referencing structs/maps) deterministically without `weak_ptr` bookkeeping overhead on every scope.

## ADR-004: Local-First Capability & Path Containment
- **Decision**: Module resolution and `fs` operations support an explicit `--sandbox-root` / project-root containment mode using `std::filesystem::weakly_canonical` symlink resolution, and remote URL imports are disallowed.
- **Rationale**: Prevents path traversal and symlink escapes in restricted mode while accurately documenting that this is capability restriction, not OS-level sandboxing.
