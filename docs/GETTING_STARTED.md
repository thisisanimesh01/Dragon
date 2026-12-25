# Getting Started with Dragon

## Prerequisites

- C++17 compiler (`clang++` or `g++`)
- CMake 3.16 or newer
- GNU Make (optional, wraps CMake commands)

## Build

```bash
git clone https://github.com/thisisanimesh01/dragon.git
cd dragon
make
```

The compiled binary is placed at `./build/dragon`.

## Run Your First Program

```bash
./build/dragon examples/hello.drn
```

## Start the Interactive REPL

```bash
./build/dragon --repl
```

Example REPL session:

```text
dragon> let x = 10
dragon> def square(n) {
...         return n * n
...     }
dragon> say square(x)
100
dragon> :quit
```
