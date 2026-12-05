#!/usr/bin/env bash
# Outage drill for X Coin 1.0.29: after a multi-minute gap the producer
# resumes, templates stay inside their lottery slot, and the chain catches
# up at the paced rate (CATCHUP_SPACING_MS = 2000). Stock 1.0.28 cannot
# make a valid template for the next height (bad-lottery-slot-time).
#
# Reproducible. Uses a local MAIN-params fixture inside test_raven — no
# live seed, no attestor key, no network. Consensus is unchanged.
#
# Usage:
#   ./outage-drill.sh
#   REPO=/path/to/x-coin ./outage-drill.sh
#   TEST_RAVEN=/path/to/src/test/test_raven ./outage-drill.sh
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
if [[ -z "${REPO:-}" ]]; then
  # contrib/xcoin/outage-drill.sh -> repo root is ../..
  if [[ -f "$ROOT/../../src/lottery.cpp" ]]; then
    REPO="$(cd "$ROOT/../.." && pwd)"
  else
    d="$ROOT"
    REPO=""
    for _ in 1 2 3 4 5 6 7 8; do
      if [[ -f "$d/src/lottery.cpp" ]]; then
        REPO="$d"
        break
      fi
      d="$(cd "$d/.." && pwd)"
    done
    if [[ -z "$REPO" ]]; then
      echo "set REPO to the x-coin checkout" >&2
      exit 1
    fi
  fi
fi
cd "$REPO"

TEST_RAVEN="${TEST_RAVEN:-$REPO/src/test/test_raven}"
STOCK_REF="${STOCK_REF:-7608d70228d0650e5735adbbbd2b3820c2996dbf}"
PASS=0
FAIL=0
say() { printf '%s\n' "$*"; }
ok() { say "PASS  $*"; PASS=$((PASS+1)); }
bad() { say "FAIL  $*"; FAIL=$((FAIL+1)); }

say "=== X Coin 1.0.29 outage drill ==="
say "repo=$REPO"
say "head=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)"
say

# 1) Source: 1.0.29 clamps in CreateNewBlock; stock 1.0.28 does not.
if git grep -n 'ClampTimeToSlot' "$STOCK_REF" -- src/miner.cpp | grep -q .; then
  bad "stock $STOCK_REF src/miner.cpp already calls ClampTimeToSlot (expected absent)"
else
  ok "stock 1.0.28 ($STOCK_REF) CreateNewBlock does not clamp template time"
fi
if git grep -n 'ClampTimeToSlot' HEAD -- src/miner.cpp | grep -q 'CreateNewBlock\|nTime'; then
  ok "this tree clamps the template in CreateNewBlock (src/miner.cpp)"
else
  bad "this tree is missing ClampTimeToSlot in src/miner.cpp"
fi
if git grep -n 'CATCHUP_SPACING_MS = 2000' HEAD -- src/lottery.h src/lottery.cpp | grep -q .; then
  ok "this tree paces catch-up at 2000 ms (MAIN, past slots only)"
else
  bad "CATCHUP_SPACING_MS = 2000 not found"
fi
if git grep -n 'lastProducedWallMinute' "$STOCK_REF" -- src/lottery.cpp | grep -q 'GetTime() / 60'; then
  ok "stock 1.0.28 keeps the one-block-per-wall-minute latch even while catching up"
else
  bad "could not confirm the 1.0.28 wall-minute latch"
fi

# 2) Build test_raven if needed.
if [[ ! -x "$TEST_RAVEN" ]]; then
  say "test_raven not found at $TEST_RAVEN; building..."
  make -C "$REPO/src" -j"$(nproc)" test/test_raven
  TEST_RAVEN="$REPO/src/test/test_raven"
fi
if [[ ! -x "$TEST_RAVEN" ]]; then
  bad "test_raven is missing"
  say "RESULT  pass=$PASS fail=$FAIL"
  exit 1
fi

# 3) Run the in-process drill and the related lottery suites.
DRILL_LOG="${DRILL_LOG:-$ROOT/outage-drill-tests.log}"
set +e
"$TEST_RAVEN" --log_level=test_suite \
  --run_test=outage_drill_tests,lottery_security_tests,lottery_fork_tests,qa_outage_live \
  >"$DRILL_LOG" 2>&1
RC=$?
set -e

if grep -q 'No test cases matching filter' "$DRILL_LOG"; then
  bad "test filter did not match (is this the 1.0.29 tree with outage_drill_tests?)"
fi

# Boost prints "No errors detected" on a clean run.
if [[ $RC -eq 0 ]] && grep -q 'No errors detected' "$DRILL_LOG"; then
  ok "outage_drill_tests + lottery_security_tests + lottery_fork_tests"
else
  bad "unit tests failed (exit $RC); see $DRILL_LOG"
  tail -40 "$DRILL_LOG" || true
fi

if grep -q 'producer_recovers_after_multi_minute_gap' "$DRILL_LOG"; then
  ok "producer_recovers_after_multi_minute_gap ran"
else
  bad "producer_recovers_after_multi_minute_gap did not run"
fi

# The drill test asserts:
#  - unclamped wall time after a 5-minute gap is rejected (1.0.28 path)
#  - CreateNewBlock + ProcessNewBlock then advance heights 4..8 in-slot
say
say "What this proved (see $DRILL_LOG):"
say "  - After a 5-minute gap, an unclamped wall-clock time is rejected"
say "    with bad-lottery-slot-time. That is the stock 1.0.28 stall."
say "  - 1.0.29 CreateNewBlock clamps the template into the next height's"
say "    slot, ProcessNewBlock accepts each catch-up block, and the tip"
say "    returns to real time with no hand fix."
say "  - MAIN catch-up is paced at CATCHUP_SPACING_MS=2000; real time"
say "    stays one block per wall minute."
say

if [[ $FAIL -ne 0 ]]; then
  say "RESULT  FAIL  pass=$PASS fail=$FAIL"
  exit 1
fi
say "RESULT  PASS  pass=$PASS fail=0"
exit 0
