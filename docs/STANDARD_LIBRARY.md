# Dragon Standard Library Reference

All built-in functions are registered in the global environment at interpreter startup.

## Core & Type Conversion

| Function | Signature | Description | Errors |
|---|---|---|---|
| `len` | `len(x)` | Returns length of a `list` or `string` as `int`. | Runtime error if `x` is not `list` or `string`. |
| `type` | `type(x)` | Returns type name (`"int"`, `"float"`, `"bool"`, `"string"`, `"null"`, `"list"`, `"function"`). | None. |
| `str` | `str(x)` | Converts any value to its string representation. | None. |
| `int` | `int(x)` | Converts `int`, `float`, `bool`, or numeric `string` to `int`. | Runtime error on invalid string or out-of-range float. |
| `float` | `float(x)` | Converts `float`, `int`, `bool`, or numeric `string` to `float`. | Runtime error on invalid string or unsupported type. |
| `bool` | `bool(x)` | Converts any value to `bool` using Dragon truthiness rules. | None. |
| `input` | `input([prompt])` | Prints optional prompt and reads one line from `stdin` (returns `null` on EOF). | None. |

## Math Functions

| Function | Signature | Description | Errors |
|---|---|---|---|
| `abs` | `abs(x)` | Absolute value (`int` or `float`). | Runtime error on non-number or `INT64_MIN` overflow. |
| `min` | `min(a, b)` or `min(list)` | Minimum of two numbers or a non-empty numeric list (exact `int64` comparison). | Runtime error on empty list, `NaN`, or non-numeric elements. |
| `max` | `max(a, b)` or `max(list)` | Maximum of two numbers or a non-empty numeric list (exact `int64` comparison). | Runtime error on empty list, `NaN`, or non-numeric elements. |
| `sqrt` | `sqrt(x)` | Square root as `float`. | Runtime error if `x < 0` or non-numeric. |
| `pow` | `pow(base, exp)` | Exponentiation as `float`. | Runtime error if non-numeric. |
| `floor` | `floor(x)` | Preserves `int` exactly; for `float`, returns largest `int <= x`. | Runtime error if non-numeric, `NaN`, `Inf`, or out of `int64` range. |
| `ceil` | `ceil(x)` | Preserves `int` exactly; for `float`, returns smallest `int >= x`. | Runtime error if non-numeric, `NaN`, `Inf`, or out of `int64` range. |

## List & Range Functions

| Function | Signature | Description | Errors |
|---|---|---|---|
| `push` | `push(list, val)` | Appends `val` to `list` in place and returns new length. | Runtime error if first arg is not a `list` or if `val` creates a cyclic list. |
| `pop` | `pop(list)` | Removes and returns the last element of `list`. | Runtime error if not a `list` or if empty. |
| `slice` | `slice(seq, start, end)` | Returns sub-list or sub-string in `[start, end)`. | Runtime error if `start`/`end` are not `int` or `seq` is invalid. |
| `range` | `range(stop)` / `range(start, stop[, step])` | Generates a list of integers. | Runtime error if step is `0`, non-int args, or size > 1,000,000. |

## String Functions

| Function | Signature | Description | Errors |
|---|---|---|---|
| `upper` | `upper(s)` | Returns uppercase copy of ASCII characters. | Runtime error if `s` is not a `string`. |
| `lower` | `lower(s)` | Returns lowercase copy of ASCII characters. | Runtime error if `s` is not a `string`. |
| `trim` | `trim(s)` | Strips leading and trailing whitespace. | Runtime error if `s` is not a `string`. |
| `split` | `split(s, sep)` | Splits `s` by non-empty `sep` into a `list` of strings. | Runtime error if `sep` is empty or args are not strings. |
| `join` | `join(list, sep)` | Joins elements of `list` (via `toString()`) with `sep`. | Runtime error if args are not `(list, string)`. |

## Standard Library Modules (21 Modules)

Import any standard library module using `import "std/<name>" as <alias>`.

### Existing Modules & Phase 5 M1 Additions
- **`std/math`**: `PI`, `E`, `abs`, `min`, `max`, `sqrt`, `pow`, `floor`, `ceil`, `round` (now validates finite numbers and `int64_t` range), `sin`, `cos`, `tan`, `log`, `clamp`, `exp(x)`, `gcd(a, b)`, `lcm(a, b)` (with overflow checks).
- **`std/strings`**: `len`, `utf8_len`, `utf8_at`, `utf8_slice`, `chars`, `upper`, `lower`, `trim`, `split`, `join`, `starts_with`, `ends_with`, `contains`, `replace`, `find`, `repeat(s, count)`, `pad_left(s, width[, fill])`, `pad_right(s, width[, fill])`, `split_lines(s)` (bounded to 16 MiB output).
- **`std/collections`**: `len`, `push`, `pop`, `slice`, `range`, `keys`, `values`, `has`, `del`, `reverse`, `sort` (now guaranteed `std::stable_sort`), `map`, `filter`, `reduce`, `sort_by(list, key_fn)`, `unique(list)`, `group_by(list, key_fn)`, `frequencies(list)`.
- **`std/json`**: `parse(s)`, `stringify(v)` (now detects cyclic lists/maps and rejects them with a runtime error).
- **`std/path`**: `join`, `basename`, `dirname`, `ext`, `stem(p)`, `normalize(p)`, `is_abs(p)`, `resolve(p)` (sandbox-checked), `relative(p, base)`.
- **`std/fs`**: `read_text`, `write_text`, `read_bytes(p) -> list<int>`, `write_bytes(p, bytes) -> bool`, `write_atomic(p, data) -> bool` (temp file + rename), `exists`, `is_file`, `is_dir`, `is_symlink`, `stat(p) -> map`, `copy(src, dst) -> bool`, `rename(src, dst) -> bool`, `mkdir(p[, recursive]) -> bool`, `list_dir(p) -> list<string>`, `remove(p) -> bool`, `remove_dir(p) -> bool` (empty dir only), `temp_file([prefix]) -> string`, `temp_dir([prefix]) -> string`. Bounds: 16 MiB file read/write/copy, 10,000 `list_dir` entries; respects `--sandbox-root`, `--read-only-fs`, `--deny-fs`. Note: path checks are language-level guards subject to OS TOCTOU on shared directories.
- **`std/datetime`**, **`std/random`**, **`std/testing`**, **`std/io`**: Existing datetime, PRNG, assertion, and I/O modules.

### `std/bytes` (Binary Data as Bounded `list<int>` in `0..255`)
- `from_utf8(s) -> list<int>`: Validates UTF-8 and returns byte list (max 16 MiB).
- `to_utf8(bytes) -> string`: Validates UTF-8 byte sequence and decodes to string.
- `from_list(list) -> list<int>`: Validates every element is an `int` in `0..255`.
- `zeros(n) -> list<int>`: Allocates `n` zero bytes (`0 <= n <= 16 MiB`).
- `len(bytes) -> int`, `slice(bytes, start, end) -> list<int>`, `concat(a, b) -> list<int>`, `equals(a, b) -> bool`, `compare(a, b) -> int` (`-1`/`0`/`1`).
- `from_int(value, width, endian) -> list<int>`: Encodes `int` into `1..8` bytes (`"big"` or `"little"` endian).
- `to_int(bytes, endian[, is_signed]) -> int`: Decodes `1..8` bytes into `int64_t` (rejects `INT64` overflow).

### `std/encoding`
- `base64_encode(bytes) -> string`, `base64_decode(s) -> list<int>`: RFC 4648 Base64 with strict length, alphabet, and padding validation. Preserves embedded zero bytes.
- `hex_encode(bytes) -> string`, `hex_decode(s) -> list<int>`: Lowercase hexadecimal encoding and strict even-length decoding.
- `url_encode(s) -> string`, `url_decode(s) -> string`: RFC 3986 percent encoding/decoding (strict `%XX` validation).

### `std/csv` (Bounded RFC 4180 Parser & Serializer)
- `parse(text[, delimiter]) -> list<list<string>>`: Parses CSV with quoted fields, `""` escapes, embedded newlines, empty fields, and Unicode. Bounds: max 16 MiB input, 100,000 rows, 1,000 columns.
- `parse_with_headers(text[, delimiter]) -> list<map<string, string>>`: Uses first row as header keys.
- `stringify(rows[, delimiter]) -> string`: Serializes list of rows with RFC 4180 quoting.

### `std/regex` (Bounded Linear-Time Thompson NFA)
- `is_match(pattern, text) -> bool`
- `find(pattern, text) -> map | null` (`{"match", "start", "end"}`)
- `find_all(pattern, text[, max_matches]) -> list<string>` (default/cap 10,000 matches)
- `replace(pattern, text, replacement) -> string`
- `split(pattern, text[, max_splits]) -> list<string>`
- **Supported Dialect**: Literals, `.`, `^`, `$`, character classes `[abc]`, `[a-z]`, `[^...]`, escapes (`\d`, `\D`, `\w`, `\W`, `\s`, `\S`, `\\`, `\.`, etc.), grouping `(...)`, alternation `|`, quantifiers `*`, `+`, `?`. Executed via Thompson NFA (no backtracking, linear-time $O(N \cdot M)$ worst case).
- **Limitations**: No backreferences, lookarounds, or bounded `{m,n}` repetition; max pattern length 4,096 chars, max 2,048 NFA states, max 1 MiB input text, max 16 MiB `replace()` output.

### `std/statistics` (Numerically Stable Welford & Linear Interpolation)
- `count(xs) -> int`, `sum(xs) -> float`, `mean(xs) -> float`, `median(xs) -> float`, `min(xs) -> float`, `max(xs) -> float`
- `variance(xs) -> float` (population, `N >= 1`), `sample_variance(xs) -> float` (`N >= 2`)
- `stddev(xs) -> float` (population, `N >= 1`), `sample_stddev(xs) -> float` (`N >= 2`)
- `percentile(xs, p) -> float`: `0 <= p <= 100` using linear interpolation between sorted order statistics.
- **Errors**: Rejects empty lists, non-numeric elements, `NaN`, and `Inf` (`sum`/`mean`/etc. validate finiteness).

### `std/net` (Bounded Synchronous TCP, Requires `--allow-net` / `--allow-net-host`)
- `resolve(host) -> list<string>`: Resolves hostname to IPv4/IPv6 strings.
- `connect(host, port[, timeout_ms]) -> int`: Connects TCP socket (`port` `1..65535`, `timeout_ms` `1..60000`, default `5000`).
- `listen(host, port[, backlog]) -> int`: Binds TCP listener (empty host defaults to `"127.0.0.1"`, `port` `0..65535`).
- `listener_port(listener) -> int`, `accept(listener[, timeout_ms]) -> int`
- `send(sock, data) -> int` (`string` or `list<int>`), `recv(sock, max_bytes[, timeout_ms]) -> list<int>`, `recv_text(sock, max_bytes[, timeout_ms]) -> string`
- `set_timeout(sock, timeout_ms) -> null`, `close(handle) -> bool` (idempotent; RAII cleanup on interpreter/VM exit).
- **Limits**: Max 64 concurrent handles, max 4 MiB per read/write buffer, max 60,000 ms timeout.

### `std/http` (Synchronous HTTP/HTTPS Client, Requires `--allow-http` / `--allow-http-host`)
- `request(method, url[, options]) -> map` (`GET`, `POST`, `PUT`, `PATCH`, `DELETE`, `HEAD`)
- `get(url[, options])`, `head(url[, options])`, `delete(url[, options])`, `post(url, body[, options])`, `put(url, body[, options])`, `patch(url, body[, options])`
- **Options**: `headers` (`map`), `body` (`string`/`list<int>`), `timeout_ms` (`1..60000`, default `10000`), `max_bytes` (`1..16 MiB`, default `4 MiB`), `follow_redirects` (`bool`, default `true`), `max_redirects` (`0..10`, default `5`), `ca_info` (`string`).
- **Response**: `{"status": int, "headers": map<string, string>, "body": string, "bytes": list<int>, "url": string}`.
- **Security**: Only `http://` and `https://` allowed (`file://` rejected); TLS certificate & hostname verification always enabled (via `libcurl` on macOS/Linux, `WinHTTP` on Windows); redirects re-checked against `--allow-http-host`.

### `std/system`
- `os() -> string`, `arch() -> string`, `version() -> string`, `cpu_count() -> int` (advisory), `cwd() -> string`
- `monotonic_ms() -> int`, `monotonic_ns() -> int`, `sleep_ms(ms) -> null` (`0..10000` ms)
- `env(name) -> string | null`, `env_keys() -> list<string>`: **Requires `--allow-env`** (denied by default).

### `std/process` (Restricted Child Execution, Requires `--allow-process` / `--allow-exec`)
- `run(exe, args[, options]) -> map`: Spawns `exe` directly with `args` (`list<string>`, max 256 args) without shell interpolation.
- **Options**: `cwd` (sandbox-checked), `env` (`map`, sanitized minimal environment by default), `timeout_ms` (`1..60000`, default `5000`), `max_bytes` (`1..4 MiB`, default `1 MiB`).
- **Returns**: `{"status": int, "stdout": string, "stderr": string, "timed_out": bool}`.
- **Limitations**: Child processes have OS-level permissions and are not OS-sandboxed by Dragon; grandchildren spawned by a timed-out child may not be terminated on all platforms.

### `std/task` (Experimental — Isolated Worker Pool & Cooperative Cancellation)
- `spawn(entry, args) -> int`: Spawns a task running `entry` (`"<module_path>::<export_name>"`) in an isolated worker `Interpreter`/`DragonVM` with deep-copied `args` (`list`). Rejects closures/functions capturing interpreter state, cyclic structures, and nested `spawn` inside workers.
- `await(task_id[, timeout_ms]) -> value`: Waits up to `timeout_ms` (`1..60000`, default `30000`) for completion; re-throws worker errors or cancellation. Timeout does **not** cancel the task.
- `await_all(task_ids[, timeout_ms]) -> list<value>`: Waits for all tasks within the total deadline.
- `status(task_id) -> string`: `"pending"`, `"running"`, `"completed"`, `"failed"`, or `"cancelled"`.
- `cancel(task_id) -> bool`: Requests cooperative cancellation (immediate for `pending`; checked at interpreter/VM steps, `sleep_ms`, and `channel` waits for `running`).
- `is_cancelled() -> bool`: Returns `true` if cancellation was requested for the current worker.
- **Limits & Guarantees**: Max 4 pool workers (configurable `1..8` via `--max-workers`), 256 active/retained tasks (already-awaited terminal tasks are automatically pruned when the limit is reached), 128 pending tasks, and **32 MiB aggregate buffered memory** across all channel queues, pending task arguments, and un-awaited task results; inherits parent `RuntimePermissions` and `sandboxRoot` without escalation; integer task/channel/socket IDs are runtime-scoped handles (not cryptographically unforgeable tokens); worker `std/net`/`std/http`/`std/process` calls are synchronous on background workers and cancel cooperatively between bounded calls.

### `std/channel` (Experimental — Bounded FIFO Message Passing)
- `create(capacity) -> int`: Creates bounded channel (`1 <= capacity <= 4096`, max 256 channels).
- `send(ch, value[, timeout_ms]) -> bool`, `try_send(ch, value) -> bool`
- `receive(ch[, timeout_ms]) -> value`, `try_receive(ch) -> map` (`{"ok", "value", "closed"}`)
- `close(ch) -> bool`, `is_closed(ch) -> bool`
- **Transferable Values**: `null`, `bool`, `int`, `float`, `string`, and non-cyclic `list`/`map` of transferable values (max depth `64`, `100,000` nodes, `4 MiB`). Deep-copied on transfer so mutations are isolated.
