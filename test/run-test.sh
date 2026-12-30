#!/bin/sh
# Run one test with a time limit, and report whether it passed.
#
# Usage: run-test.sh NAME SECONDS LOG COMMAND [ARGUMENT...]
#
# The output goes to LOG; if the test fails, print the end of it.

name=$1
limit=$2
log=$3
shift 3

start=$(date +%s)
"$@" > "$log" 2>&1 &
pid=$!
timed_out=
while kill -0 "$pid" 2>/dev/null; do
  if [ $(($(date +%s) - start)) -ge "$limit" ]; then
    timed_out=1
    kill -9 "$pid"
    break
  fi
  sleep 0.2
done
wait "$pid" 2>/dev/null
status=$?
elapsed=$(($(date +%s) - start))

if [ -n "$timed_out" ]; then
  result="timed out"
elif [ "$status" -ne 0 ]; then
  result="exit status $status"
else
  echo "PASS: $name (${elapsed}s)"
  exit 0
fi

echo "FAIL: $name ($result, ${elapsed}s): $*"
tail -n 40 "$log" | sed 's/^/    /'
exit 1
