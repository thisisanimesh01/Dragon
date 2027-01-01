#!/usr/bin/env bash
set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
TEST_CASES_DIR="$SCRIPT_DIR/test_cases"
RESULTS_DIR="$SCRIPT_DIR/results"
DRAGON_BIN="${DRAGON_BIN:-$REPO_ROOT/build/dragon}"

if [ ! -x "$DRAGON_BIN" ]; then
    echo "Error: Dragon binary not found or not executable at: $DRAGON_BIN" >&2
    echo "Build it first with 'make release' or set DRAGON_BIN=/path/to/dragon." >&2
    exit 1
fi

mkdir -p "$RESULTS_DIR"

shopt -s nullglob
test_files=("$TEST_CASES_DIR"/*.drn)
if [ ${#test_files[@]} -eq 0 ]; then
    echo "No .drn files found in $TEST_CASES_DIR" >&2
    exit 1
fi

expected_exit_for() {
    case "$1" in
        05_runtime_error_diagnostic) echo 5 ;;
        *) echo 0 ;;
    esac
}

total=0
parity_matches=0
parity_diffs=0
unexpected_failures=0

for drn_file in "${test_files[@]}"; do
    base_name="$(basename "$drn_file" .drn)"
    result_file="$RESULTS_DIR/${base_name}.txt"
    expected_exit="$(expected_exit_for "$base_name")"
    total=$((total + 1))

    tree_out="$("$DRAGON_BIN" --engine=tree "$drn_file" 2>&1)"
    tree_exit=$?

    vm_out="$("$DRAGON_BIN" --engine=vm -O0 "$drn_file" 2>&1)"
    vm_exit=$?

    vm_o1_out="$("$DRAGON_BIN" --engine=vm -O1 "$drn_file" 2>&1)"
    vm_o1_exit=$?

    if [ "$tree_exit" -eq "$expected_exit" ] && [ "$vm_exit" -eq "$expected_exit" ] && [ "$vm_o1_exit" -eq "$expected_exit" ]; then
        if [ "$expected_exit" -eq 0 ]; then
            status_label="PASS"
        else
            status_label="EXPECTED_ERROR($expected_exit)"
        fi
    else
        status_label="UNEXPECTED_FAILURE(expected=$expected_exit, tree=$tree_exit, vm_o0=$vm_exit, vm_o1=$vm_o1_exit)"
        unexpected_failures=$((unexpected_failures + 1))
    fi

    if [ "$tree_exit" -eq "$vm_exit" ] && [ "$tree_exit" -eq "$vm_o1_exit" ] && \
       [ "$tree_out" = "$vm_out" ] && [ "$tree_out" = "$vm_o1_out" ]; then
        parity_status="MATCH"
        parity_matches=$((parity_matches + 1))
    elif [ "$tree_exit" -eq "$vm_exit" ] && [ "$tree_exit" -eq "$vm_o1_exit" ]; then
        parity_status="EXIT_MATCH_DIAGNOSTIC_DIFFER"
        parity_diffs=$((parity_diffs + 1))
    else
        parity_status="DIFFER"
        parity_diffs=$((parity_diffs + 1))
    fi

    {
        printf 'Test Case: %s.drn\n' "$base_name"
        printf 'Status: %s\n' "$status_label"
        printf 'Expected Exit Code: %d\n' "$expected_exit"
        printf 'Engine Parity: %s\n\n' "$parity_status"
        printf '=== Tree-Walk Engine (--engine=tree) ===\n'
        printf 'Exit Code: %d\n' "$tree_exit"
        printf 'Output:\n'
        if [ -n "$tree_out" ]; then
            printf '%s\n' "$tree_out"
        else
            printf '<empty>\n'
        fi
        printf '\n=== Bytecode VM Engine (--engine=vm -O0) ===\n'
        printf 'Exit Code: %d\n' "$vm_exit"
        printf 'Output:\n'
        if [ -n "$vm_out" ]; then
            printf '%s\n' "$vm_out"
        else
            printf '<empty>\n'
        fi
        printf '\n=== Bytecode VM Engine (--engine=vm -O1) ===\n'
        printf 'Exit Code: %d\n' "$vm_o1_exit"
        printf 'Output:\n'
        if [ -n "$vm_o1_out" ]; then
            printf '%s\n' "$vm_o1_out"
        else
            printf '<empty>\n'
        fi
    } > "$result_file"

    printf '[%s] %s.drn (status=%s, tree=%d, vm_o0=%d, vm_o1=%d, parity=%s) -> results/%s.txt\n' \
        "$base_name" "$base_name" "$status_label" "$tree_exit" "$vm_exit" "$vm_o1_exit" "$parity_status" "$base_name"
done

printf '\nRan %d demonstrations (%d engine parity matches, %d differences, %d unexpected failures).\n' \
    "$total" "$parity_matches" "$parity_diffs" "$unexpected_failures"

if [ "$unexpected_failures" -ne 0 ]; then
    exit 1
fi
