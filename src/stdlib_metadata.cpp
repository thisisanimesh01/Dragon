#include "stdlib_metadata.h"

namespace dragon {

const std::vector<StdlibFunctionMeta>& globalBuiltinMetadata() {
    static const std::vector<StdlibFunctionMeta> kBuiltins = {
        {"len", "len(x)", "int", "Returns byte/element length of a string or list.", "", "", 1, 1},
        {"type", "type(x)", "string", "Returns runtime type name of x.", "", "", 1, 1},
        {"str", "str(x)", "string", "Converts value x to its string representation.", "", "", 1, 1},
        {"int", "int(x)", "int", "Converts int, float, bool, or numeric string to int.", "", "", 1, 1},
        {"float", "float(x)", "float", "Converts float, int, bool, or numeric string to float.", "", "", 1, 1},
        {"bool", "bool(x)", "bool", "Converts any value to bool using Dragon truthiness rules.", "", "", 1, 1},
        {"input", "input([prompt])", "string | null", "Prints optional prompt and reads one line from stdin.", "", "", 0, 1},
        {"abs", "abs(x)", "int | float", "Returns absolute value of a number.", "", "", 1, 1},
        {"min", "min(a, b) | min(list)", "int | float", "Returns minimum of two numbers or a non-empty numeric list.", "", "", 1, 2},
        {"max", "max(a, b) | max(list)", "int | float", "Returns maximum of two numbers or a non-empty numeric list.", "", "", 1, 2},
        {"sqrt", "sqrt(x)", "float", "Returns square root of non-negative number x.", "", "", 1, 1},
        {"pow", "pow(base, exp)", "float", "Raises base to exp.", "", "", 2, 2},
        {"floor", "floor(x)", "int", "Largest integer <= x.", "", "", 1, 1},
        {"ceil", "ceil(x)", "int", "Smallest integer >= x.", "", "", 1, 1},
        {"push", "push(list, val)", "int", "Appends val to list in place and returns new length.", "", "Rejects cycles", 2, 2},
        {"pop", "pop(list)", "any", "Removes and returns the last element of list.", "", "", 1, 1},
        {"slice", "slice(seq, start, end)", "list | string", "Returns sub-list or sub-string in [start, end).", "", "", 3, 3},
        {"range", "range(stop) | range(start, stop[, step])", "list<int>", "Generates a list of integers.", "", "Max 1,000,000 elements", 1, 3},
        {"upper", "upper(s)", "string", "Returns ASCII uppercase copy of s.", "", "", 1, 1},
        {"lower", "lower(s)", "string", "Returns ASCII lowercase copy of s.", "", "", 1, 1},
        {"trim", "trim(s)", "string", "Strips leading and trailing whitespace.", "", "", 1, 1},
        {"split", "split(s, sep)", "list<string>", "Splits s by non-empty sep.", "", "", 2, 2},
        {"join", "join(list, sep)", "string", "Joins elements of list with sep.", "", "", 2, 2},
        {"utf8_len", "utf8_len(s)", "int", "Returns Unicode codepoint count of UTF-8 string s.", "", "", 1, 1},
        {"utf8_at", "utf8_at(s, index)", "string", "Returns single UTF-8 codepoint at codepoint index.", "", "", 2, 2},
        {"utf8_slice", "utf8_slice(s, start, end)", "string", "Returns UTF-8 codepoint slice [start, end).", "", "", 3, 3},
        {"chars", "chars(s)", "list<string>", "Returns list of single-codepoint UTF-8 strings.", "", "", 1, 1},
    };
    return kBuiltins;
}

const std::vector<StdlibModuleMeta>& allStdlibModuleMetadata() {
    static const std::vector<StdlibModuleMeta> kModules = {
        {"std/math", "stable", "", "Mathematical constants and numeric functions.", {
            {"PI", "PI", "float", "Ratio of a circle's circumference to its diameter.", "", "", 0, 0, true},
            {"E", "E", "float", "Euler's number.", "", "", 0, 0, true},
            {"abs", "abs(x)", "int | float", "Absolute value.", "", "", 1, 1},
            {"min", "min(a, b) | min(list)", "int | float", "Minimum value.", "", "", 1, 2},
            {"max", "max(a, b) | max(list)", "int | float", "Maximum value.", "", "", 1, 2},
            {"sqrt", "sqrt(x)", "float", "Square root.", "", "", 1, 1},
            {"pow", "pow(base, exp)", "float", "Exponentiation.", "", "", 2, 2},
            {"floor", "floor(x)", "int", "Floor to int.", "", "", 1, 1},
            {"ceil", "ceil(x)", "int", "Ceiling to int.", "", "", 1, 1},
            {"round", "round(x)", "int", "Rounds finite number to nearest int64.", "", "Rejects NaN/Inf", 1, 1},
            {"sin", "sin(x)", "float", "Sine of x (radians).", "", "", 1, 1},
            {"cos", "cos(x)", "float", "Cosine of x (radians).", "", "", 1, 1},
            {"tan", "tan(x)", "float", "Tangent of x (radians).", "", "", 1, 1},
            {"log", "log(x)", "float", "Natural logarithm (x > 0).", "", "", 1, 1},
            {"clamp", "clamp(x, lo, hi)", "int | float", "Clamps x to [lo, hi].", "", "", 3, 3},
            {"exp", "exp(x)", "float", "Exponential e^x.", "", "", 1, 1},
            {"gcd", "gcd(a, b)", "int", "Greatest common divisor.", "", "Checked overflow", 2, 2},
            {"lcm", "lcm(a, b)", "int", "Least common multiple.", "", "Checked overflow", 2, 2},
        }},
        {"std/strings", "stable", "", "String manipulation and UTF-8 helpers.", {
            {"len", "len(s)", "int", "Byte length of string.", "", "", 1, 1},
            {"utf8_len", "utf8_len(s)", "int", "Unicode codepoint count.", "", "", 1, 1},
            {"utf8_at", "utf8_at(s, idx)", "string", "Codepoint at index.", "", "", 2, 2},
            {"utf8_slice", "utf8_slice(s, start, end)", "string", "Codepoint slice [start, end).", "", "", 3, 3},
            {"chars", "chars(s)", "list<string>", "List of UTF-8 codepoint strings.", "", "", 1, 1},
            {"upper", "upper(s)", "string", "ASCII uppercase.", "", "", 1, 1},
            {"lower", "lower(s)", "string", "ASCII lowercase.", "", "", 1, 1},
            {"trim", "trim(s)", "string", "Trim leading/trailing whitespace.", "", "", 1, 1},
            {"split", "split(s, sep)", "list<string>", "Split by non-empty separator.", "", "", 2, 2},
            {"join", "join(list, sep)", "string", "Join list elements with separator.", "", "", 2, 2},
            {"starts_with", "starts_with(s, prefix)", "bool", "Checks if s starts with prefix.", "", "", 2, 2},
            {"ends_with", "ends_with(s, suffix)", "bool", "Checks if s ends with suffix.", "", "", 2, 2},
            {"contains", "contains(s, sub)", "bool", "Checks if s contains sub.", "", "", 2, 2},
            {"replace", "replace(s, from, to)", "string", "Replaces all occurrences of from with to.", "", "", 3, 3},
            {"find", "find(s, sub)", "int", "Byte index of sub or -1.", "", "", 2, 2},
            {"repeat", "repeat(s, count)", "string", "Repeats s count times.", "", "Max 16 MiB", 2, 2},
            {"pad_left", "pad_left(s, width[, fill])", "string", "Pads s on the left to width.", "", "Max 16 MiB", 2, 3},
            {"pad_right", "pad_right(s, width[, fill])", "string", "Pads s on the right to width.", "", "Max 16 MiB", 2, 3},
            {"split_lines", "split_lines(s)", "list<string>", "Splits text on \\n or \\r\\n.", "", "", 1, 1},
        }},
        {"std/collections", "stable", "", "List and map utilities and higher-order functions.", {
            {"len", "len(x)", "int", "Collection length.", "", "", 1, 1},
            {"push", "push(list, val)", "int", "Appends val in place.", "", "", 2, 2},
            {"pop", "pop(list)", "any", "Pops last element.", "", "", 1, 1},
            {"slice", "slice(list, start, end)", "list", "Sub-list [start, end).", "", "", 3, 3},
            {"range", "range(stop) | range(start, stop[, step])", "list<int>", "Integer range.", "", "", 1, 3},
            {"keys", "keys(map)", "list", "Map keys.", "", "", 1, 1},
            {"values", "values(map)", "list", "Map values.", "", "", 1, 1},
            {"has", "has(map, key)", "bool", "True if key exists in map.", "", "", 2, 2},
            {"del", "del(map, key)", "bool", "Removes key from map.", "", "", 2, 2},
            {"reverse", "reverse(list)", "list", "Reversed copy of list.", "", "", 1, 1},
            {"sort", "sort(list)", "list", "Stable-sorted copy of list.", "", "", 1, 1},
            {"map", "map(list, fn)", "list", "Maps fn over list elements.", "", "", 2, 2},
            {"filter", "filter(list, pred)", "list", "Filters elements matching pred.", "", "", 2, 2},
            {"reduce", "reduce(list, fn, initial)", "any", "Left-folds list using fn(acc, item).", "", "", 3, 3},
            {"sort_by", "sort_by(list, key_fn)", "list", "Stable-sorts by key_fn(item).", "", "", 2, 2},
            {"unique", "unique(list)", "list", "Deduplicates hashable items preserving order.", "", "", 1, 1},
            {"group_by", "group_by(list, key_fn)", "map", "Groups items by key_fn(item).", "", "", 2, 2},
            {"frequencies", "frequencies(list)", "map<any, int>", "Counts occurrences of hashable items.", "", "", 1, 1},
        }},
        {"std/json", "stable", "", "JSON parsing and serialization.", {
            {"parse", "parse(s)", "any", "Parses JSON string into Dragon values.", "", "Max depth 128", 1, 1},
            {"stringify", "stringify(v)", "string", "Serializes Dragon value to JSON.", "", "Rejects cycles; max depth 128", 1, 1},
        }},
        {"std/path", "stable", "", "Portable path manipulation.", {
            {"join", "join(a, b)", "string", "Joins and normalizes two path segments.", "", "", 2, 2},
            {"basename", "basename(p)", "string", "Returns filename component.", "", "", 1, 1},
            {"dirname", "dirname(p)", "string", "Returns parent directory.", "", "", 1, 1},
            {"ext", "ext(p)", "string", "Returns file extension.", "", "", 1, 1},
            {"stem", "stem(p)", "string", "Returns filename without final extension.", "", "", 1, 1},
            {"normalize", "normalize(p)", "string", "Lexically normalizes path.", "", "", 1, 1},
            {"is_abs", "is_abs(p)", "bool", "True if path is absolute.", "", "", 1, 1},
            {"resolve", "resolve(p)", "string", "Resolves canonical path within sandbox.", "", "Respects --sandbox-root", 1, 1},
            {"relative", "relative(p, base)", "string", "Returns p relative to base.", "", "", 2, 2},
        }},
        {"std/fs", "stable", "", "Sandboxed filesystem operations.", {
            {"read_text", "read_text(p)", "string", "Reads UTF-8/text file.", "", "Max 16 MiB; --sandbox-root", 1, 1},
            {"write_text", "write_text(p, s)", "bool", "Writes text file.", "", "Max 16 MiB; --read-only-fs", 2, 2},
            {"read_bytes", "read_bytes(p)", "list<int>", "Reads file as byte list 0..255.", "", "Max 16 MiB", 1, 1},
            {"write_bytes", "write_bytes(p, bytes)", "bool", "Writes byte list to file.", "", "Max 16 MiB", 2, 2},
            {"write_atomic", "write_atomic(p, data)", "bool", "Writes via temp file + rename.", "", "Max 16 MiB", 2, 2},
            {"exists", "exists(p)", "bool", "True if path exists.", "", "", 1, 1},
            {"is_file", "is_file(p)", "bool", "True if path is a regular file.", "", "", 1, 1},
            {"is_dir", "is_dir(p)", "bool", "True if path is a directory.", "", "", 1, 1},
            {"is_symlink", "is_symlink(p)", "bool", "True if path is a symbolic link.", "", "", 1, 1},
            {"stat", "stat(p)", "map", "Returns size, is_file, is_dir, is_symlink, modified_ms.", "", "", 1, 1},
            {"copy", "copy(src, dst)", "bool", "Copies regular file (<= 16 MiB).", "", "", 2, 2},
            {"rename", "rename(src, dst)", "bool", "Renames/moves file or directory.", "", "", 2, 2},
            {"mkdir", "mkdir(p[, recursive])", "bool", "Creates directory.", "", "", 1, 2},
            {"list_dir", "list_dir(p)", "list<string>", "Sorted directory entries.", "", "Max 10,000 entries", 1, 1},
            {"remove", "remove(p)", "bool", "Removes file or empty directory.", "", "", 1, 1},
            {"remove_dir", "remove_dir(p)", "bool", "Removes empty directory.", "", "", 1, 1},
            {"temp_file", "temp_file([prefix])", "string", "Creates a temporary file.", "", "", 0, 1},
            {"temp_dir", "temp_dir([prefix])", "string", "Creates a temporary directory.", "", "", 0, 1},
        }},
        {"std/datetime", "stable", "", "Wall-clock timestamps.", {
            {"now_ms", "now_ms()", "int", "Current Unix epoch time in milliseconds.", "", "", 0, 0},
            {"now_sec", "now_sec()", "int", "Current Unix epoch time in seconds.", "", "", 0, 0},
        }},
        {"std/random", "stable", "", "Thread-local PRNG.", {
            {"seed", "seed(n)", "null", "Seeds the current thread's PRNG.", "", "", 1, 1},
            {"rand_int", "rand_int(min, max)", "int", "Uniform integer in [min, max].", "", "", 2, 2},
            {"rand_float", "rand_float()", "float", "Uniform float in [0.0, 1.0).", "", "", 0, 0},
        }},
        {"std/testing", "stable", "", "Test assertion helpers.", {
            {"assert_eq", "assert_eq(actual, expected)", "bool", "Throws runtime error if actual != expected.", "", "", 2, 2},
            {"assert_true", "assert_true(cond)", "bool", "Throws runtime error if cond is falsy.", "", "", 1, 1},
        }},
        {"std/io", "stable", "", "Standard input and output.", {
            {"input", "input([prompt])", "string | null", "Reads a line from stdin.", "", "", 0, 1},
            {"println", "println([val])", "null", "Prints val followed by newline.", "", "", 0, 1},
        }},
        {"std/bytes", "stable", "", "Bounded binary byte-list operations (0..255).", {
            {"from_utf8", "from_utf8(s)", "list<int>", "Validates UTF-8 and converts to byte list.", "", "Max 16 MiB", 1, 1},
            {"to_utf8", "to_utf8(bytes)", "string", "Validates UTF-8 byte list and decodes to string.", "", "Max 16 MiB", 1, 1},
            {"from_list", "from_list(list)", "list<int>", "Validates integer list elements are in 0..255.", "", "Max 16 MiB", 1, 1},
            {"zeros", "zeros(n)", "list<int>", "Allocates n zero bytes.", "", "Max 16 MiB", 1, 1},
            {"len", "len(bytes)", "int", "Returns byte count.", "", "", 1, 1},
            {"slice", "slice(bytes, start, end)", "list<int>", "Returns byte slice [start, end).", "", "", 3, 3},
            {"concat", "concat(a, b)", "list<int>", "Concatenates two byte lists.", "", "Max 16 MiB", 2, 2},
            {"equals", "equals(a, b)", "bool", "Byte-wise equality check.", "", "", 2, 2},
            {"compare", "compare(a, b)", "int", "Lexicographical comparison (-1, 0, 1).", "", "", 2, 2},
            {"from_int", "from_int(value, width, endian)", "list<int>", "Encodes int into 1..8 bytes ('big' or 'little').", "", "", 3, 3},
            {"to_int", "to_int(bytes, endian[, is_signed])", "int", "Decodes 1..8 bytes to int64.", "", "Rejects uint64 overflow", 2, 3},
        }},
        {"std/encoding", "stable", "", "Base64, Hexadecimal, and URL percent encoding.", {
            {"base64_encode", "base64_encode(bytes)", "string", "RFC 4648 Base64 encoding.", "", "", 1, 1},
            {"base64_decode", "base64_decode(s)", "list<int>", "Strict RFC 4648 Base64 decoding.", "", "", 1, 1},
            {"hex_encode", "hex_encode(bytes)", "string", "Lowercase hexadecimal encoding.", "", "", 1, 1},
            {"hex_decode", "hex_decode(s)", "list<int>", "Strict even-length hex decoding.", "", "", 1, 1},
            {"url_encode", "url_encode(s)", "string", "RFC 3986 percent encoding.", "", "", 1, 1},
            {"url_decode", "url_decode(s)", "string", "Strict %XX percent decoding.", "", "", 1, 1},
        }},
        {"std/csv", "stable", "", "Bounded RFC 4180 CSV parser and serializer.", {
            {"parse", "parse(text[, delimiter])", "list<list<string>>", "Parses CSV rows.", "", "16 MiB, 100k rows, 1k cols", 1, 2},
            {"parse_with_headers", "parse_with_headers(text[, delimiter])", "list<map<string, string>>", "Parses CSV using first row as header keys.", "", "16 MiB, 100k rows, 1k cols", 1, 2},
            {"stringify", "stringify(rows[, delimiter])", "string", "Serializes rows with RFC 4180 quoting.", "", "16 MiB, 100k rows, 1k cols", 1, 2},
        }},
        {"std/regex", "stable", "", "Bounded linear-time O(N*M) Thompson NFA regex.", {
            {"is_match", "is_match(pattern, text)", "bool", "True if pattern matches anywhere in text.", "", "4 KiB pat, 2048 states, 1 MiB text", 2, 2},
            {"find", "find(pattern, text)", "map | null", "First leftmost-longest match {match, start, end}.", "", "", 2, 2},
            {"find_all", "find_all(pattern, text[, max_matches])", "list<string>", "Finds up to max_matches matches.", "", "Max 10,000 matches", 2, 3},
            {"replace", "replace(pattern, text, replacement)", "string", "Replaces matches with replacement.", "", "Max 16 MiB output", 3, 3},
            {"split", "split(pattern, text[, max_splits])", "list<string>", "Splits text by regex pattern.", "", "Max 10,000 splits", 2, 3},
        }},
        {"std/statistics", "stable", "", "Numerically stable descriptive statistics.", {
            {"count", "count(xs)", "int", "Element count.", "", "", 1, 1},
            {"sum", "sum(xs)", "float", "Sum of finite numbers.", "", "Rejects empty/NaN/Inf", 1, 1},
            {"mean", "mean(xs)", "float", "Arithmetic mean (Welford).", "", "", 1, 1},
            {"median", "median(xs)", "float", "Median of sorted values.", "", "", 1, 1},
            {"min", "min(xs)", "float", "Minimum numeric value.", "", "", 1, 1},
            {"max", "max(xs)", "float", "Maximum numeric value.", "", "", 1, 1},
            {"variance", "variance(xs)", "float", "Population variance (N >= 1).", "", "", 1, 1},
            {"sample_variance", "sample_variance(xs)", "float", "Sample variance (N >= 2).", "", "", 1, 1},
            {"stddev", "stddev(xs)", "float", "Population standard deviation (N >= 1).", "", "", 1, 1},
            {"sample_stddev", "sample_stddev(xs)", "float", "Sample standard deviation (N >= 2).", "", "", 1, 1},
            {"percentile", "percentile(xs, p)", "float", "Linear-interpolated percentile for p in 0..100.", "", "", 2, 2},
        }},
        {"std/net", "stable", "--allow-net", "Bounded synchronous TCP networking.", {
            {"resolve", "resolve(host)", "list<string>", "Resolves hostname to IPv4/IPv6 strings.", "--allow-net", "Max 64 IPs", 1, 1},
            {"connect", "connect(host, port[, timeout_ms])", "int", "Connects TCP socket with timeout.", "--allow-net", "Max 64 handles; 1..60000 ms", 2, 3},
            {"listen", "listen(host, port[, backlog])", "int", "Binds TCP listener (empty host -> 127.0.0.1).", "--allow-net", "Port 0..65535", 2, 3},
            {"listener_port", "listener_port(listener)", "int", "Returns bound port of listener.", "--allow-net", "", 1, 1},
            {"accept", "accept(listener[, timeout_ms])", "int", "Accepts incoming TCP connection.", "--allow-net", "1..60000 ms", 1, 2},
            {"send", "send(sock, data)", "int", "Sends string or byte list.", "--allow-net", "Max 4 MiB", 2, 2},
            {"recv", "recv(sock, max_bytes[, timeout_ms])", "list<int>", "Receives up to max_bytes bytes.", "--allow-net", "Max 4 MiB", 2, 3},
            {"recv_text", "recv_text(sock, max_bytes[, timeout_ms])", "string", "Receives and validates UTF-8 text.", "--allow-net", "Max 4 MiB", 2, 3},
            {"set_timeout", "set_timeout(sock, timeout_ms)", "null", "Sets socket read/write timeout.", "--allow-net", "1..60000 ms", 2, 2},
            {"close", "close(handle)", "bool", "Idempotent socket/listener close.", "--allow-net", "", 1, 1},
        }},
        {"std/http", "stable", "--allow-http", "Bounded synchronous HTTP/HTTPS client with TLS verification.", {
            {"request", "request(method, url[, options])", "map", "Sends HTTP/HTTPS request; returns {status, headers, body, bytes, url}.", "--allow-http", "Max 16 MiB, 60s timeout", 2, 3},
            {"get", "get(url[, options])", "map", "HTTP/HTTPS GET request.", "--allow-http", "", 1, 2},
            {"post", "post(url, body[, options])", "map", "HTTP/HTTPS POST request.", "--allow-http", "", 2, 3},
            {"put", "put(url, body[, options])", "map", "HTTP/HTTPS PUT request.", "--allow-http", "", 2, 3},
            {"patch", "patch(url, body[, options])", "map", "HTTP/HTTPS PATCH request.", "--allow-http", "", 2, 3},
            {"delete", "delete(url[, options])", "map", "HTTP/HTTPS DELETE request.", "--allow-http", "", 1, 2},
            {"head", "head(url[, options])", "map", "HTTP/HTTPS HEAD request.", "--allow-http", "", 1, 2},
        }},
        {"std/system", "stable", "", "Portable system information and gated environment access.", {
            {"os", "os()", "string", "Operating system name ('macos', 'linux', 'windows', 'unknown').", "", "", 0, 0},
            {"arch", "arch()", "string", "CPU architecture ('arm64', 'x86_64', 'x86', 'unknown').", "", "", 0, 0},
            {"version", "version()", "string", "Dragon runtime version string.", "", "", 0, 0},
            {"cpu_count", "cpu_count()", "int", "Advisory hardware thread concurrency.", "", "", 0, 0},
            {"cwd", "cwd()", "string", "Current working directory ('.' in sandbox).", "", "", 0, 0},
            {"monotonic_ms", "monotonic_ms()", "int", "Monotonic clock in milliseconds.", "", "", 0, 0},
            {"monotonic_ns", "monotonic_ns()", "int", "Monotonic clock in nanoseconds.", "", "", 0, 0},
            {"sleep_ms", "sleep_ms(ms)", "null", "Cooperatively cancellable sleep.", "", "0..10000 ms", 1, 1},
            {"env", "env(name)", "string | null", "Reads environment variable.", "--allow-env", "", 1, 1},
            {"env_keys", "env_keys()", "list<string>", "Lists sorted environment variable names.", "--allow-env", "", 0, 0},
        }},
        {"std/process", "stable", "--allow-process", "Restricted non-shell child-process execution.", {
            {"run", "run(exe, args[, options])", "map", "Spawns exe directly without shell; returns {status, stdout, stderr, timed_out}.", "--allow-process", "Max 256 args, 4 MiB, 60s", 2, 3},
        }},
        {"std/task", "experimental", "", "Experimental isolated worker-pool tasks with cooperative cancellation.", {
            {"spawn", "spawn(entry, args)", "int", "Spawns isolated worker for 'module::export' with deep-copied args.", "", "Max 4 workers (1..8), 256 tasks", 2, 2},
            {"await", "await(task_id[, timeout_ms])", "any", "Waits for task completion; timeout does not cancel task.", "", "1..60000 ms", 1, 2},
            {"await_all", "await_all(task_ids[, timeout_ms])", "list", "Waits for all tasks within total deadline.", "", "1..60000 ms", 1, 2},
            {"status", "status(task_id)", "string", "Returns pending, running, completed, failed, or cancelled.", "", "", 1, 1},
            {"cancel", "cancel(task_id)", "bool", "Requests cooperative cancellation.", "", "", 1, 1},
            {"is_cancelled", "is_cancelled()", "bool", "True if cancellation was requested for current worker.", "", "", 0, 0},
        }},
        {"std/channel", "experimental", "", "Experimental bounded FIFO message-passing channels.", {
            {"create", "create(capacity)", "int", "Creates bounded channel (1..4096).", "", "Max 256 channels, 32 MiB agg", 1, 1},
            {"send", "send(ch, value[, timeout_ms])", "bool", "Sends transferable value with backpressure.", "", "Max 4 MiB payload", 2, 3},
            {"receive", "receive(ch[, timeout_ms])", "any", "Receives next FIFO value or throws on closed empty channel.", "", "", 1, 2},
            {"try_send", "try_send(ch, value)", "bool", "Non-blocking send; returns false if full.", "", "", 2, 2},
            {"try_receive", "try_receive(ch)", "map", "Non-blocking receive; returns {ok, value, closed}.", "", "", 1, 1},
            {"close", "close(ch)", "bool", "Idempotently closes channel and wakes waiters.", "", "", 1, 1},
            {"is_closed", "is_closed(ch)", "bool", "True if channel is closed.", "", "", 1, 1},
        }},
    };
    return kModules;
}

const StdlibModuleMeta* findStdlibModuleMetadata(const std::string& moduleName) {
    for (const auto& m : allStdlibModuleMetadata()) {
        if (m.name == moduleName) return &m;
    }
    return nullptr;
}

const StdlibFunctionMeta* findStdlibFunctionMetadata(const std::string& moduleName, const std::string& fnName) {
    const auto* mod = findStdlibModuleMetadata(moduleName);
    if (!mod) return nullptr;
    for (const auto& f : mod->exports) {
        if (f.name == fnName) return &f;
    }
    return nullptr;
}

} // namespace dragon
