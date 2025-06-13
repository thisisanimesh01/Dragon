[Phase 1 ✅]   Lexer → Parser → AST → Interpreter (let, say)

[Phase 2 🔄]   Expressions + Conditions + Loops + Functions

[Phase 3 🧰]   REPL + Compiler + WASM + Packages + Docs


In more detial :


---

## ✅ Phase 1: Core Infrastructure and Basic Features (Completed)

| Feature             | Description                                                              | Status   |
|---------------------|--------------------------------------------------------------------------|----------|
| 🔧 Project Setup     | Folder structure (`src/`), Makefile, `.drn` extension                    | ✅ Done   |
| 🧠 Lexer             | Tokenizes code into keywords, strings, numbers, identifiers, operators   | ✅ Done   |
| 📘 Parser            | Parses token list into AST supporting `say`, `let`                       | ✅ Done   |
| 🗣️ Say Statement     | Prints string or variable value                                           | ✅ Done   |
| 📝 Let Statement     | Declares and stores variables                                             | ✅ Done   |
| 🗃️ Variable Table    | Stores key-value variables in interpreter                                | ✅ Done   |
| 🎉 Clean Output      | Prints only user-intended results, suppresses debug tokens               | ✅ Done   |
| 📁 Example Support   | Run `.drn` scripts like `./dragon examples/hello.drn`                    | ✅ Done   |

---

## 🔄 Phase 2: Language Features In Development / Next Milestones

| Feature                  | Description                                                             | Status      |
|--------------------------|-------------------------------------------------------------------------|-------------|
| ➕ Arithmetic Expressions | `let sum = 5 + 3` with operator precedence                              | 🔄 In Progress |
| 📐 Expression Evaluator  | AST support for infix operations like `+`, `-`, `*`, `/`                 | 🔲 To Do    |
| 🔍 Say Expression Eval   | Support printing evaluated expressions `say x + 2`                      | 🔲 To Do    |
| 🔁 Loops                 | Add `repeat` or `while` loop for repetition                             | 🔲 To Do    |
| 📌 If-Else Control Flow  | Conditional logic: `if`, `else`, comparisons (`>`, `<`, `==`)          | 🔲 To Do    |
| 🧪 Boolean Logic         | `true`, `false`, logical operators `&&`, `||`, `!`                      | 🔲 To Do    |
| 📦 Function Definitions  | Declare functions with `def` and call them                              | 🔲 To Do    |
| 🏗️ Block Scopes          | Scope isolation for functions/blocks                                    | 🔲 To Do    |
| ⏩ Return Statements      | Allow returning values from functions                                   | 🔲 To Do    |

---

## 🚀 Phase 3: Developer Experience and Power Features (Advanced Goals)

| Feature                  | Description                                                             | Status   |
|--------------------------|-------------------------------------------------------------------------|----------|
| 🧑‍💻 REPL                 | Interactive shell (`dragon >`) for testing code                         | 🔲 To Do |
| 📤 Input Handling        | `let name = input()` to get user input                                 | 🔲 To Do |
| 🧱 Standard Library       | Math, String, Date, System modules                                      | 🔲 To Do |
| 📚 Module System         | `import` feature to include other `.drn` files                          | 🔲 To Do |
| 🛠️ Error Handling        | Descriptive syntax errors with line/column info                         | 🔲 To Do |
| 🧵 Multiline Code Blocks | Support for `{}` or indentation-based blocks                            | 🔲 To Do |
| 💻 Compiler Support      | Compile `.drn` into bytecode or native C++/Rust                         | 🔲 To Do |
| 🌐 WebAssembly           | Compile Dragon code to run in browsers                                  | 🔲 To Do |
| 📦 Package Manager       | `dragon install mathlib` – manage reusable packages                     | 🔲 To Do |
| 🧪 Unit Testing          | `test` blocks to verify language behavior                               | 🔲 To Do |
| 🧑‍🎓 Official Docs        | Documentation, cheatsheet, quickstart                                   | 🔲 To Do |

---

## 🛠 Getting Started

1. **Build the language**
   ```bash
   make
