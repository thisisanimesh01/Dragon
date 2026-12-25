# Security Policy

## Scope and Reliability Boundaries

Dragon includes defensive reliability limits:
- Maximum source file size (`16 MiB`)
- Maximum parser & call stack depth (`--max-depth`, `1..1024`, default `256`)
- Execution step budget (`--max-steps`, default `10,000,000`)
- Checked signed 64-bit integer arithmetic and bounds-checked indexing
- Validated `.drnc` bytecode checksums and headers
- Optional `--sandbox-root` path containment (using `weakly_canonical`) for module imports and `std/fs`

**Important**: These limits are reliability and capability guards, **not** an operating-system security sandbox. Do not run untrusted code in Dragon without OS-level isolation (containers, VMs, or seccomp/sandbox-exec).

## Reporting a Vulnerability

Please report security issues privately via GitHub Security Advisories or by opening a minimal issue without exploit payloads at https://github.com/thisisanimesh01/Dragon/issues.
