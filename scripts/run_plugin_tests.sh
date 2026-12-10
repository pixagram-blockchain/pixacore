#!/bin/bash
# Run every suite of plugin_test, the way the GitLab pipeline does: the witness suites, then the rest.
# The two parts run one after the other: both start nodes that listen on local ports.
#
# Usage:
#   ./scripts/run_plugin_tests.sh [path/to/plugin_test] [minutes per part]
#
# Results, next to the binary:
#   plugin_test_results.xml   merged JUnit
#   plugin_test.log           combined output

set -u

PLUGIN_TEST="${1:-build/tests/unit/plugin_test}"
MINUTES="${2:-45}"

if [ ! -x "$PLUGIN_TEST" ]; then
    echo "Error: plugin_test not found or not executable: $PLUGIN_TEST"
    echo "Usage: $0 [path/to/plugin_test] [minutes per part]"
    exit 1
fi

PLUGIN_TEST_ABS=$(readlink -f "$PLUGIN_TEST")
OUTPUT_DIR=$(dirname "$PLUGIN_TEST_ABS")
PLUGIN_TEST_TMPDIR=$(mktemp -d -t plugin_test_tmp.XXXXXX)
echo "Using plugin_test: $PLUGIN_TEST_ABS"
echo "Temp directory: $PLUGIN_TEST_TMPDIR"

FAILED=""
run_part() {
    local name="$1" filter="$2"
    echo ""
    echo "=== plugin_test: $name ==="
    (
        cd "$PLUGIN_TEST_TMPDIR" || exit 1
        # -k: a process that ignores SIGTERM (stuck on a lock) is killed a minute later
        HIVE_TEMPDIR="$PLUGIN_TEST_TMPDIR/$name" timeout -k 1m "${MINUTES}m" "$PLUGIN_TEST_ABS" --run_test="$filter" \
            --log_format=JUNIT --log_sink="plugin_test_$name.xml" --log_level=error > "plugin_test_$name.log" 2>&1
    )
    local ret=$?
    echo "plugin_test $name exited with code $ret"
    [ "$ret" -eq 0 ] || FAILED="$FAILED $name"
}

run_part witness 'witness_tests'
run_part api '!witness_tests'

cd "$PLUGIN_TEST_TMPDIR" || exit 1
{
    echo '<?xml version="1.0" encoding="UTF-8"?>'
    echo '<testsuites>'
    for f in plugin_test_witness.xml plugin_test_api.xml; do
        [ -f "$f" ] && sed -n '/<testsuite/,/<\/testsuite>/p' "$f"
    done
    echo '</testsuites>'
} > "$OUTPUT_DIR/plugin_test_results.xml"
cat plugin_test_witness.log plugin_test_api.log > "$OUTPUT_DIR/plugin_test.log" 2>/dev/null

echo ""
if [ -z "$FAILED" ]; then
    echo "=== plugin_test passed ==="
    exit 0
fi
echo "=== plugin_test FAILED:$FAILED ==="
echo "Results in: $OUTPUT_DIR (plugin_test_results.xml, plugin_test.log)"
exit 1
