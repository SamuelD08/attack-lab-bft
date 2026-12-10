## Attacks (averages over the seeds)

| Scenario | SAFE | LIVE | Accepted | Mean latency (µs) | p95 latency (µs) | Messages/request | Bytes/request |
|---|---|---|---|---|---|---|---|
| Honest | 10/10 | 10/10 | 100 | 1,618 | 1,965 | 32.0 | 7,204 |
| Silent backup | 10/10 | 10/10 | 100 | 1,926 | 2,329 | 32.0 | 7,204 |
| Wrong reply | 10/10 | 10/10 | 100 | 1,675 | 2,016 | 32.0 | 7,204 |
| Flood | 10/10 | 10/10 | 100 | 1,624 | 1,948 | 62.0 | 13,894 |
| Equivocation | 10/10 | 10/10 | 100 | 1,928 | 2,295 | 25.4 | 5,717 |
| Silent primary | 10/10 | 0/10 | 0 | - | - | - | - |
| Forged (before fix) | 0/10 | 0/10 | - | - | - | - | - |
| Forged (after fix) | 10/10 | 0/10 | 0 | - | - | - | - |
| Equivocation-stuck | 10/10 | 0/10 | 1 | 1,561 | 1,561 | 2,426.0 | 552,346 |

When a scenario is not LIVE, the latency and per-request columns only describe the few requests that were accepted: do not compare them with the LIVE rows.

## Realistic network (averages over the seeds)

| Profile | SAFE | LIVE | Accepted (mean) | Mean latency (µs) | p95 latency (µs) | Throughput (req/s) |
|---|---|---|---|---|---|---|
| ideal | 10/10 | 10/10 | 300/300 | 2,856 | 3,338 | 1,042 |
| jitter | 10/10 | 10/10 | 300/300 | 2,949 | 3,593 | 1,006 |
| duplicates | 10/10 | 10/10 | 300/300 | 2,946 | 3,581 | 1,007 |
| loss-0.1% | 10/10 | 6/10 | 234/300 | 3,187 | 4,236 | 622 |
| loss-1% | 10/10 | 0/10 | 64/300 | 3,153 | 4,426 | 39 |
| partition | 10/10 | 10/10 | 300/300 | 4,016 | 5,729 | 739 |
