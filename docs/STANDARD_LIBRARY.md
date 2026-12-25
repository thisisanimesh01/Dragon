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
