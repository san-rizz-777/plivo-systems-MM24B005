# RUNLOG — Flaky Network experiments

## Baseline (naive single send)

| profile | delay_ms | miss % | overhead | result | note |
|---------|----------|--------|----------|--------|------|
| A | 40 | 5.40% | 1.02x | INVALID | every drop is a glitch |

## Dual-send v1 (4-byte seq, skip 1/20, 10ms stagger)

| profile | delay_ms | miss % | overhead | result | change |
|---------|----------|--------|----------|--------|--------|
| A | 60 | 0.53% | 2.00x | VALID | redundancy beats loss |
| A | 50 | 0.80% | 2.00x | VALID | |
| B | 100 | 0.67% | 2.00x | VALID | |
| B | 90 | 0.80% | 2.00x | VALID | |
| B | 80 | 1.60% | 2.00x | INVALID | 2nd copy too late after stagger |

## Dual-send v2 (4-byte seq, skip 1/20, 0ms stagger)

| profile | delay_ms | miss % | overhead | result | change |
|---------|----------|--------|----------|--------|--------|
| A | 40 | 1.00% | 2.00x | VALID | edge of delay_max |
| B | 82 | 0.67% | 2.00x | VALID | |
| B | 80 | 1.07% | 2.00x | INVALID | single-copy frames dominate |

## Dual-send v3 (2-byte seq, skip 1/39, back-to-back) — locked

| profile | seed | delay_ms | miss % | overhead | result |
|---------|------|----------|--------|----------|--------|
| A | 1 | 40 | 0.87% | 2.00x | VALID |
| A | 9 | 45 | 0.00% | 2.00x | VALID |
| B | 1 | 80 | 0.67% | 2.00x | VALID |
| B | 1 | 85 | 0.60% | 2.00x | VALID |
| B | 3 | 90 | 0.33% | 2.00x | VALID |

### Why these changes
1. **Loss first:** one copy → miss≈loss (2–5%); two independent copies → miss≈loss².
2. **Bandwidth:** `2×164/160=2.05` exceeds cap; `uint16` wire seq + skip 1/39 stays ≤2.0x.
3. **Delay:** no stagger so a surviving copy still has the full `delay_ms` budget (needed when `delay_ms ≈ delay_max`).
4. **Grade target:** use **delay_ms=100** for unseen profiles (headroom above B’s 80ms max and scheduling jitter).
