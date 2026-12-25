# Dragon Language Specification (v0.1.0)

## 1. Overview

Dragon (`.drn`) is a dynamically typed, lexically scoped, general-purpose interpreted programming language implemented in C++17. It combines a clean, readable syntax (`let`, `say`, `def`, `if`/`else`, `while`, `for`) with strict lexical/syntax/semantic validation, explicit runtime type semantics, and configurable execution safety limits.

## 2. Source Encoding and Lexical Structure

Dragon source files are UTF-8 or ASCII text files with the `.drn` extension. Identifiers are restricted to ASCII characters for deterministic, locale-independent tokenization; string literals and comments may contain any valid UTF-8 bytes.

### 2.1 Whitespace and Comments

- Horizontal whitespace (`' '`, `'\t'`, `'\r'`) separates tokens and is otherwise ignored.
- Newlines (`'\n'`) are significant statement terminators (`NEWLINE` tokens), except where suppressed inside grouping delimiters (`(...)`, `[...]`) or immediately following a binary operator, unary operator, comma, or assignment operator.
- Line comments start with `//` or `#` (supporting `#!` shebangs on line 1) and extend to the end of the line (not consuming the trailing `'\n'`).

### 2.2 Reserved Keywords

```
let      say      if       else     while    for      in
def      return   break    continue true     false    null
```

Keywords are case-sensitive and cannot be used as identifiers.

### 2.3 Identifiers

```ebnf
identifier ::= ( 'a'..'z' | 'A'..'Z' | '_' ) ( 'a'..'z' | 'A'..'Z' | '0'..'9' | '_' )*
```

### 2.4 Literals

```ebnf
int_literal    ::= digit+
float_literal  ::= digit+ '.' digit+
string_literal ::= '"' ( escape_seq | [^"\\\n] )* '"'
escape_seq     ::= '\' ( 'n' | 't' | 'r' | '\\' | '"' | '0' )
bool_literal   ::= 'true' | 'false'
null_literal   ::= 'null'
digit          ::= '0'..'9'
```

Malformed numbers (e.g., `12.`, `1.2.3`, `12abc`), unterminated strings, unrecognized escape sequences (e.g., `\q`), and unrecognized characters produce a **Lexical Error** (exit code `2`) with filename, line, and column.

### 2.5 Operators and Punctuation

| Category | Tokens |
|---|---|
| Arithmetic | `+`, `-`, `*`, `/`, `%` |
| Assignment | `=` |
| Comparison | `==`, `!=`, `<`, `<=`, `>`, `>=` |
| Logical | `&&`, `\|\|`, `!` |
| Delimiters | `(`, `)`, `{`, `}`, `[`, `]`, `,`, `;`, `NEWLINE` |

## 3. Formal Grammar (EBNF)

```ebnf
program        ::= terminator* ( statement terminator* )* EOF
terminator     ::= NEWLINE | ';'

statement      ::= let_stmt
                 | say_stmt
                 | if_stmt
                 | while_stmt
                 | for_stmt
                 | def_stmt
                 | return_stmt
                 | break_stmt
                 | continue_stmt
                 | block_stmt
                 | expr_stmt

let_stmt       ::= 'let' identifier '=' expression
say_stmt       ::= 'say' expression
if_stmt        ::= 'if' expression block_stmt ( 'else' ( if_stmt | block_stmt ) )?
while_stmt     ::= 'while' expression block_stmt
for_stmt       ::= 'for' identifier 'in' expression block_stmt
def_stmt       ::= 'def' identifier '(' param_list? ')' block_stmt
param_list     ::= identifier ( ',' identifier )*
return_stmt    ::= 'return' expression?
break_stmt     ::= 'break'
continue_stmt  ::= 'continue'
block_stmt     ::= '{' terminator* ( statement terminator* )* '}'
expr_stmt      ::= expression

expression     ::= assignment
assignment     ::= logic_or ( '=' assignment )?
logic_or       ::= logic_and ( '||' logic_and )*
logic_and      ::= equality ( '&&' equality )*
equality       ::= comparison ( ( '==' | '!=' ) comparison )*
comparison     ::= term ( ( '<' | '<=' | '>' | '>=' ) term )*
term           ::= factor ( ( '+' | '-' ) factor )*
factor         ::= unary ( ( '*' | '/' | '%' ) unary )*
unary          ::= ( '!' | '-' | '+' ) unary | postfix
postfix        ::= primary ( '(' arg_list? ')' | '[' expression ']' )*
arg_list       ::= expression ( ',' expression )*
primary        ::= int_literal
                 | float_literal
                 | string_literal
                 | bool_literal
                 | null_literal
                 | identifier
                 | list_literal
                 | '(' expression ')'
list_literal   ::= '[' ( expression ( ',' expression )* ','? )? ']'
```

### 3.1 Operator Precedence and Associativity

From lowest to highest precedence:

| Precedence | Operator(s) | Description | Associativity |
|---|---|---|---|
| 1 (lowest) | `=` | Assignment (target must be identifier or `expr[index]`) | Right-to-left |
| 2 | `\|\|` | Logical OR (short-circuiting) | Left-to-right |
| 3 | `&&` | Logical AND (short-circuiting) | Left-to-right |
| 4 | `==`, `!=` | Equality / Inequality | Left-to-right |
| 5 | `<`, `<=`, `>`, `>=` | Relational comparison | Left-to-right |
| 6 | `+`, `-` | Addition / Concatenation, Subtraction | Left-to-right |
| 7 | `*`, `/`, `%` | Multiplication, Division, Modulo | Left-to-right |
| 8 | `!`, `-`, `+` | Logical NOT, Unary negation, Unary plus | Right-to-left |
| 9 (highest) | `(...)`, `[...]` | Function call, List/String indexing | Left-to-right |

## 4. Type System and Runtime Semantics

Dragon has 7 runtime value types:

| Type | C++ Representation | Description |
|---|---|---|
| `Int` | `int64_t` | 64-bit signed integer |
| `Float` | `double` | IEEE-754 double-precision floating-point |
| `Bool` | `bool` | `true` or `false` |
| `String` | `std::string` | Immutable byte/UTF-8 string (empty `""` is valid) |
| `Null` | `std::monostate` | Absence of a value (`null`) |
| `List` | `std::shared_ptr<std::vector<Value>>` | Mutable, dynamically sized, heterogeneous sequence |
| `Function` | `std::shared_ptr<Callable>` | User-defined closure (`def`) or native built-in function |

### 4.1 Numeric Promotion and Arithmetic

- `Int op Int` -> `Int` for `+`, `-`, `*`, `/`, `%`.
  - Integer division `/` truncates toward zero.
  - Division or modulo by zero raises a **Runtime Error**.
  - Signed 64-bit integer overflow (`+`, `-`, `*`, unary `-` on `INT64_MIN`, `INT64_MIN / -1`, `INT64_MIN % -1`) is checked explicitly before execution and raises a **Runtime Error** (no C++ signed overflow UB).
- If either operand of `+`, `-`, `*`, `/` is `Float` (and the other is `Int` or `Float`), the `Int` is promoted to `Float` and the result is `Float`. Division by `0.0` raises a **Runtime Error**.
- `%` is defined only for `Int % Int`.
- `+` on `String + String` performs string concatenation. Mixing `String` with non-`String` in `+` is a **Runtime Error** (use `str(x)` for explicit conversion).
- `+` on `List + List` returns a new concatenated `List`.

### 4.2 Truthiness and Logical Operators

- Falsy values: `false`, `null`, `0`, `0.0`, `""` (empty string), `[]` (empty list).
- Truthy values: all other values (non-zero numbers, non-empty strings, non-empty lists, functions).
- `!x` returns `!isTruthy(x)` as a `Bool`.
- `a && b` evaluates `a`; if falsy, returns `a` (or `false`—Dragon returns `Bool` `false` or the short-circuited value; specifically, `a && b` and `a || b` evaluate left-to-right, short-circuit without evaluating `b`, and return `Bool` `true`/`false`? Wait: returning `Bool` for `&&` and `||` is standard in C-like languages, e.g. `say false && ...` prints `false`. Let's specify: `&&` and `||` short-circuit and return `Bool`).

### 4.3 Equality and Comparison

- `==` and `!=`:
  - `Int` and `Float` compare numerically using exact 64-bit integer / IEEE-754 comparison (no lossy `double` rounding of `int64_t`).
  - `Null == Null` is `true`.
  - `Bool == Bool`, `String == String` compare by value.
  - `List == List` compares element-by-element recursively.
  - `Function == Function` compares by identity.
  - Values of different types (other than `Int`/`Float`) are never equal (`==` returns `false`, `!=` returns `true`).
- `<`, `<=`, `>`, `>=`:
  - Defined for numeric pairs (`Int`/`Float`) and `String`/`String` (lexicographical). Other combinations raise a **Runtime Error**.

### 4.4 Indexing

- Lists (`list[i]`) and Strings (`str[i]`) support 0-based integer indexing (`0 <= i < len`).
- Negative or out-of-bounds indices, or non-integer indices, raise a **Runtime Error**.
- List element assignment (`list[i] = val`) mutates the list in place. String element assignment is a **Runtime Error** (strings are immutable).
- **Cyclic List Prevention**: Creating a direct or indirect list reference cycle via `push()` or `list[i] = val` is rejected with a **Runtime Error**.

## 5. Variables, Lexical Scope, and Functions

- **Declaration (`let x = expr`)**: Declares `x` in the **current** lexical scope. Redeclaring `x` in the same scope is a **Runtime/Semantic Error** (in REPL top-level, redeclaring `let x = ...` in the global scope is permitted or updates the binding—let's allow `let` shadowing in nested blocks, and reject duplicate `let` in the same local block!).
- **Lookup and Assignment (`x`, `x = expr`)**: Walks the lexical scope chain outward from the innermost scope to the global scope. Assigning to an undeclared variable raises a **Runtime Error**.
- **Lexical Scoping & Closures**: Functions (`def`) capture their defining lexical environment (`std::shared_ptr<Environment>`). Calling a function creates a new child environment whose parent is the captured defining environment.
- **Return Semantics**: `return expr` exits the innermost enclosing function and yields the evaluated value; `return` without an expression yields `null`. Reaching the end of a function body without `return` yields `null`.

## 6. Control Flow and Static Semantic Validation

Before execution, a static semantic pass validates:
1. `return` appears only inside a `def` function body.
2. `break` and `continue` appear only inside a `while` or `for` loop body (not crossing `def` boundaries).
3. Assignment targets are valid l-values (identifier or index expression).
4. Duplicate parameter names in `def` are rejected.

Any violation produces a **Semantic Error** (exit code `4`) before any code runs.

## 7. Runtime Safety Limits and Exit Codes

Configurable defaults:
- Maximum parser nesting depth: `256`
- Maximum call stack depth: `256`
- Execution step budget: `10,000,000` statements/expressions (0 = unlimited if explicitly configured, default `10,000,000`)
- Maximum source file size: `16 MiB`

Exit codes:
- `0`: Success
- `1`: CLI / I/O error
- `2`: Lexical error
- `3`: Syntax error
- `4`: Semantic error
- `5`: Runtime error
