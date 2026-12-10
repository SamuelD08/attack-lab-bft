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
| ideal | 100/100 | 100/100 | 300/300 | 2,848 | 3,337 | 1,045 |
| jitter | 100/100 | 100/100 | 300/300 | 2,942 | 3,588 | 1,008 |
| duplicates | 100/100 | 100/100 | 300/300 | 2,941 | 3,590 | 1,008 |
| loss-0.1% | 100/100 | 60/100 | 239/300 | 3,158 | 4,222 | 657 |
| loss-1% | 100/100 | 0/100 | 46/300 | 3,170 | 4,627 | 25 |
| partition | 100/100 | 100/100 | 300/300 | 3,993 | 5,637 | 744 |
