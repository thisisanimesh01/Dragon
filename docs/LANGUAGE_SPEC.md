# Dragon Language Specification (v0.2.0)

## 1. Overview

Dragon (`.drn`) is a dynamically typed, lexically scoped, general-purpose programming language implemented in C++17 with dual execution engines: a reference AST tree-walk interpreter (`--engine=tree`) and a stack-based bytecode virtual machine (`--engine=vm`).

## 2. Source Encoding and Lexical Structure

Dragon source files are **valid UTF-8** text files (`.drn`). Invalid UTF-8 byte sequences, overlong encodings, and UTF-16 surrogates are rejected with a **Lexical Error** (exit code `2`).

### 2.1 Whitespace and Comments

- Horizontal whitespace (`' '`, `'\t'`, `'\r'`) separates tokens.
- Newlines (`'\n'`) terminate statements unless inside `(...)` or `[...]`, or immediately following a binary/compound/assignment operator.
- Line comments start with `//` or `#` (supporting `#!` shebangs) and run to `\n`.

### 2.2 Reserved Keywords

```
let      const    say      if       else     while    for      in
def      fn       return   break    continue true     false    null
try      catch    finally  throw    struct   this     import   export   as
```

### 2.3 Identifiers & Literals

```ebnf
identifier     ::= ( 'a'..'z' | 'A'..'Z' | '_' ) ( 'a'..'z' | 'A'..'Z' | '0'..'9' | '_' )*
int_literal    ::= digit+
float_literal  ::= digit+ '.' digit+
string_literal ::= '"' ( escape_seq | interpolation | [^"\\\n] )* '"'
interpolation  ::= '${' expression '}'
escape_seq     ::= '\' ( 'n' | 't' | 'r' | '\\' | '"' | '0' | '$' )
bool_literal   ::= 'true' | 'false'
null_literal   ::= 'null'
```

### 2.4 Operators and Punctuation

| Category | Tokens |
|---|---|
| Arithmetic | `+`, `-`, `*`, `/`, `%` |
| Assignment & Compound | `=`, `+=`, `-=`, `*=`, `/=`, `%=` |
| Comparison & Membership | `==`, `!=`, `<`, `<=`, `>`, `>=`, `in` |
| Logical | `&&`, `\|\|`, `!` |
| Delimiters & Access | `(`, `)`, `{`, `}`, `[`, `]`, `,`, `:`, `.`, `;`, `=>`, `...`, `NEWLINE` |

## 3. Formal Grammar (EBNF)

```ebnf
program        ::= terminator* ( statement terminator* )* EOF
terminator     ::= NEWLINE | ';'

statement      ::= let_stmt | const_stmt | say_stmt | if_stmt | while_stmt
                 | for_stmt | def_stmt | struct_stmt | return_stmt
                 | break_stmt | continue_stmt | try_stmt | throw_stmt
                 | import_stmt | export_stmt | block_stmt | expr_stmt

let_stmt       ::= 'let' identifier '=' expression
const_stmt     ::= 'const' identifier '=' expression
say_stmt       ::= 'say' expression
if_stmt        ::= 'if' expression block_stmt ( 'else' ( if_stmt | block_stmt ) )?
while_stmt     ::= 'while' expression block_stmt
for_stmt       ::= 'for' identifier 'in' expression block_stmt
def_stmt       ::= 'def' identifier '(' param_list? ')' block_stmt
param_list     ::= param ( ',' param )*
param          ::= '...' identifier | identifier ( '=' expression )?
struct_stmt    ::= 'struct' identifier '{' terminator* ( struct_member terminator* )* '}'
struct_member  ::= identifier | def_stmt
return_stmt    ::= 'return' expression?
break_stmt     ::= 'break'
continue_stmt  ::= 'continue'
try_stmt       ::= 'try' block_stmt ( 'catch' identifier? block_stmt )? ( 'finally' block_stmt )?
throw_stmt     ::= 'throw' expression
import_stmt    ::= 'import' string_literal ( 'as' identifier )?
export_stmt    ::= 'export' ( let_stmt | const_stmt | def_stmt | struct_stmt | identifier )
block_stmt     ::= '{' terminator* ( statement terminator* )* '}'
expr_stmt      ::= expression

expression     ::= assignment
assignment     ::= logic_or ( ( '=' | '+=' | '-=' | '*=' | '/=' | '%=' ) assignment )?
logic_or       ::= logic_and ( '||' logic_and )*
logic_and      ::= equality ( '&&' equality )*
equality       ::= comparison ( ( '==' | '!=' ) comparison )*
comparison     ::= term ( ( '<' | '<=' | '>' | '>=' | 'in' ) term )*
term           ::= factor ( ( '+' | '-' ) factor )*
factor         ::= unary ( ( '*' | '/' | '%' ) unary )*
unary          ::= ( '!' | '-' | '+' ) unary | postfix
postfix        ::= primary ( '(' arg_list? ')' | '[' slice_or_index ']' | '.' identifier )*
slice_or_index ::= expression ( ':' expression? )? | ':' expression?
arg_list       ::= expression ( ',' expression )*
primary        ::= int_literal | float_literal | string_literal | bool_literal | null_literal
                 | identifier | 'this' | list_literal | map_literal | fn_expr | '(' expression ')'
list_literal   ::= '[' ( expression ( ',' expression )* ','? )? ']'
map_literal    ::= '{' ( map_entry ( ',' map_entry )* ','? )? '}'
map_entry      ::= expression ':' expression
fn_expr        ::= 'fn' '(' param_list? ')' ( block_stmt | '=>' expression )
```

### 3.1 Precedence and Associativity (Lowest to Highest)

1. `=`, `+=`, `-=`, `*=`, `/=`, `%=` (Right-to-left)
2. `||` (Left-to-right, short-circuit)
3. `&&` (Left-to-right, short-circuit)
4. `==`, `!=` (Left-to-right)
5. `<`, `<=`, `>`, `>=`, `in` (Left-to-right)
6. `+`, `-` (Left-to-right)
7. `*`, `/`, `%` (Left-to-right)
8. `!`, `-`, `+` (Right-to-left)
9. `(...)`, `[...]`, `[a:b]`, `.member` (Left-to-right)

## 4. Type System, Equality & Semantics

- **Types**: `int` (`int64_t`), `float` (`double`), `bool`, `string` (UTF-8), `null`, `list`, `map`, `function`, `struct_type`, `struct_instance`, `module`. Binary data in `std/bytes` and `std/encoding` is represented as a bounded `list<int>` with byte elements in `0..255` (up to 16 MiB) to preserve core type compatibility.
- **Exact Numeric Comparison**: `int` and `float` compare via exact 64-bit integer / IEEE-754 comparison (`compareNumbers`), without lossy `double` rounding of `int64_t`. `NaN` comparisons return `false` for `==`, `<`, `<=`, `>`, `>=`, and `true` for `!=`.
- **Cyclic List Prevention**: Direct or indirect list reference cycles via `push()` or `list[i] = val` are rejected with a Runtime Error.
- **Unicode & Indexing**: `len(s)` and `s[i]` operate on UTF-8 bytes for O(1) indexing and v0.1.0 compatibility; `utf8_len(s)`, `utf8_at(s, i)`, `utf8_slice(s, a, b)`, and `chars(s)` operate on Unicode codepoints. Negative indices `a[-1]` are rejected as out-of-bounds.
- **Immutability**: `const` bindings cannot be reassigned.
- **Exceptions**: `throw expr` unwinds to the nearest enclosing `try { ... } catch err { ... }`. Runtime errors (e.g. division by zero) are catchable and bind a map `{"type": "runtime", "message": "...", "line": N}`. `finally` blocks always execute on normal exit, `return`, `break`, `continue`, or uncaught `throw`.
- **Safety Limits & Exit Codes**:
  - `0`: Success, `1`: CLI/I/O error, `2`: Lexical error, `3`: Syntax error, `4`: Semantic error, `5`: Runtime error.
  - Limits (`--max-depth` in `1..1024`, `--max-steps`) are reliability guards, **not** an OS-level security sandbox.
- **Concurrency & Isolation (Experimental)**: `std/task` executes `"module::export"` entries in isolated worker `Interpreter`/`DragonVM` instances with inherited `RuntimePermissions` and deep-copied transferable values (`null`, `bool`, `int`, `float`, `string`, non-cyclic `list`/`map`). Mutable AST, VM, GC, `Environment`, and closure objects are never shared across workers.
