# Contributing to Dragon

1. Fork https://github.com/thisisanimesh01/Dragon and create a branch from `main`.
2. Build and run all tests:
   ```bash
   make test
   make sanitizers
   ```
3. Format modified `.drn` files with `dragon fmt` and run `dragon lint`.
4. Add unit, differential (Tree-Walk vs VM), and/or CLI tests for all changes.
5. Open a Pull Request targeting `main` with a clear summary and test evidence.
