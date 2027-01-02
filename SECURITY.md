# Security Policy

## Scope and Reliability Boundaries

Dragon includes defensive reliability limits:
- Maximum source file size (`16 MiB`)
- Maximum parser & call stack depth (`--max-depth`, `1..1024`, default `256`)
- Execution step budget (`--max-steps`, default `10,000,000`)
- Checked signed 64-bit integer arithmetic and bounds-checked indexing
- Validated `.drnc` bytecode checksums and headers
- Optional `--sandbox-root` path containment (using `weakly_canonical`) for module imports, `std/fs`, and `std/process` `cwd`
- Deny-by-default runtime permissions for `std/net` (`--allow-net`, `--allow-net-host`), `std/http` (`--allow-http`, `--allow-http-host`), `std/system` environment access (`--allow-env`), and `std/process` (`--allow-process`, `--allow-exec`), plus `--read-only-fs` and `--deny-fs`
- TLS certificate and hostname verification enabled by default in `std/http`, `file://` rejected, redirect destinations re-checked against permissions, and no shell interpolation in `std/process`
- Isolated task execution in `std/task` (experimental): workers inherit parent `RuntimePermissions` and `sandboxRoot` without escalation, communicate only via deep-copied transferable values (`std/channel`), and never share mutable AST/VM/GC/Environment state

**Important**: These limits are reliability and capability guards, **not** an operating-system security sandbox. Permitted child processes run with their own OS-level permissions, and filesystem path checks are subject to OS TOCTOU on shared directories. Do not run untrusted code in Dragon without OS-level isolation (containers, VMs, or seccomp/sandbox-exec).

## Reporting a Vulnerability

Please report security issues privately via GitHub Security Advisories or by opening a minimal issue without exploit payloads at https://github.com/thisisanimesh01/Dragon/issues.
