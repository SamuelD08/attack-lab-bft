# Attack Lab for BFT Consensus

An attack lab for Byzantine fault-tolerant (BFT) consensus. It runs a simplified PBFT algorithm with n = 3f+1 replicas (here n = 4 and f = 1). 
The replicated services are represented by key-value store, and the system runs on a deterministic network simulator.
Different attacks are implemented and the lab compare an honest runs with the different scenario.
The goal is to understand the algorithm, the attacks and the costs for each attack.
In each run, the lab checks every run automatically:

- **safe**: no honest replica executes a wrong or conflicting request, and clients only accept correct answers;
- **live**: every client request is answered.

## What is in the lab

| Part | What it does |
|---|---|
| **Simulator** (`src/sim`) | Deterministic discrete-event simulator: the same seed always gives the same run. Each message takes 100 µs plus a random 0–500 µs. A *delivery policy* can delay, drop or duplicate messages. The simulator records a trace and counters (messages and bytes sent, per message type). |
| **Protocol** (`src/protocol`) | PBFT normal case: REQUEST, PRE-PREPARE, PREPARE, COMMIT, REPLY. Window of 10 sequence numbers, in-order execution, duplicate detection. A replica commits when it is prepared and has 2f + 1 matching COMMITs. The client accepts an answer after f + 1 matching replies and resends its request after 4 ms (at most 5 times). |
| **Signatures** (`src/crypto`) | Every message is signed with Ed25519 (libsodium). The client also signs its request, so a faulty primary cannot change it. |
| **Key-value store** (`src/kv`) | The replicated service: `Put` and `Get`. |
| **Checker** (`src/check`) | Checks six invariants after each run and prints a verdict (see below). |
| **Experiments** (`main.cpp`, `src/experiments`) | One command per scenario. Each command prints one CSV line per seed. |
| **Plots** (`scripts/plot_results.py`) | Turns the CSV files into the figures and tables of the report. |

### The invariants

Safety invariants (checked on the honest replicas only):

- **Agreement**: two honest replicas never execute different requests in the same slot.
- **SameState**: honest replicas that executed the same slots have the same key-value store.
- **Validity**: every executed request was really sent by a client without changes.
- **ExactlyOnce**: no request is executed twice.
- **CorrectAnswer**: every answer a client accepts is the correct result of its request.

Liveness invariant:

- **Progress**: every request sent by a client is accepted.

A run is **SAFE** when the five safety invariants hold, and **LIVE** when Progress holds.
Otherwise it is **UNSAFE** or **STUCK**, and the failed invariants are listed.

### What is not implemented

The lab doesn't implement the view change, checkpoints, state transfer and retransmission between replicas.
A faulty primary or a loss message can stop the system. A replica that falls behind never catches up.

## Requirements

- A C++20 compiler (GCC 11+ or Clang 14+)
- CMake 3.20 or newer, pkg-config
- libsodium
- GoogleTest (downloaded by CMake when the project is configured)
- For the figures: Python 3 and matplotlib

On Ubuntu or Debian:

```bash
sudo apt install build-essential cmake pkg-config libsodium-dev python3-venv
```

## Build and test

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

## Usage

```bash
./build/attack_lab_bft <command> [--seed=N]
```

Without a command, the program prints the list of commands.

| Command | Scenario | Faulty node | Expected verdict |
|---|---|---|---|
| `normal` | One request; prints the full message trace (uses `--seed`, default 42) | – | – |
| `honest-runs` | No fault | – | SAFE, LIVE |
| `silent-backup` | A crashed backup: the network drops all its messages | replica 3 | SAFE, LIVE |
| `silent-primary` | A crashed primary | replica 0 | SAFE, STUCK |
| `silent-primary-little` | One request; prints the full message trace (uses `--seed`, default 42) ; a crashed primary | replica 0 | SAFE, STUCK |
| `wrong-reply-attack` | Replies with a wrong value | replica 2 | SAFE, LIVE |
| `forged-request-attack` | The primary changes the client's request and recomputes the digest | replica 0 | SAFE, STUCK |
| `flood-attack` | Sends 10 copies (invalid signature) with every PREPARE | replica 2 | SAFE, LIVE |
| `equivocation-attack` | The primary sends an older, genuine request to replica 3 for the same sequence number | replica 0 | SAFE, LIVE |
| `equivocation-stuck-attack` | The primary sends request A to replica 1 and an older request B to replicas 2 and 3 | replica 0 | SAFE, STUCK |
| `realistic-network` | Honest system, 3 clients, 6 network profiles (see below) | network | see below |

Each scenario runs **10 seeds × 100 requests** and ignores `--seed` (except `normal`, `silent-backup-little` and `silent-primary-little`). 
It prints one CSV line per seed on stdout. The details of failed invariants go to stderr.

The exit code is 1 when a run is not SAFE and LIVE, so the STUCK scenarios exit with 1 on purpose. 
`realistic-network` exits with 1 only when a run is UNSAFE.

### CSV columns

```
seed,safety,liveness,failed,mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request
```

- `failed`: the invariants that failed (`none` when all hold).
- `mean_latency_us`, `p95_latency_us`: time from the first send of a request to its acceptance, over the accepted requests. The p95 is the latency below which 95% of the requests are.
- `accepted`: number of accepted requests (out of 100).
- `messages_per_request`, `bytes_per_request`: everything sent on the network, divided by the number of accepted requests. Messages that the network drops are included.

When a run is STUCK, the latency and per-request columns only describe the few requests
that were accepted.

### Network profiles (`realistic-network`)

3 clients send 100 requests each (each client waits for an answer before sending the next
request). 10 seeds per profile, all replicas honest.

| Profile | Network |
|---|---|
| `ideal` | Only the base delay (100–600 µs) |
| `jitter` | 2% of messages are delayed by 0.5–2 ms more |
| `duplicates` | `jitter`, and 5% of messages arrive twice |
| `loss-0.1%` | `jitter`, 1% duplicates, and 0.1% of messages are lost |
| `loss-1%` | `jitter`, 1% duplicates, and 1% of messages are lost |
| `partition` | `jitter`, and replica 3 is cut off from 20 ms to 60 ms |

Columns: `profile,seed,safety,liveness,failed,accepted,issued,mean_latency_us,p95_latency_us,throughput_req_per_s,duration_ms,dropped,duplicated,spiked,min_executed,max_executed`.
`min_executed` and `max_executed` are the last slot executed by the slowest and the fastest replica.

## Reproducing the results

Run every scenario into `results/`:

```bash
mkdir -p your_results
B=./build/attack_lab_bft
$B honest-runs               > your_results/honest.csv
$B silent-backup             > your_results/silent_backup.csv
$B silent-primary            > your_results/silent_primary.csv
$B wrong-reply-attack        > your_results/wrong_reply.csv
$B flood-attack              > your_results/flood.csv
$B equivocation-attack       > your_results/equivocation.csv 2> your_results/equivocation.log
$B equivocation-stuck-attack > your_results/equivocation_stuck.csv
$B forged-request-attack     > your_results/forged_fix.csv
$B realistic-network         > your_results/realistic_network.csv
```

That will create a new folder `your_results` with all the results

Two runs need a temporary change in the code:

- **Forged request, before the fix.** In `Replica::onMessagePrePrepare`, comment out the
  client-signature check (`if (!signer.verifyRequest(m.payload)) return;`), rebuild, run
  `forged-request-attack > results/forged_before_fix.csv`, then put the check back.
- **Partition with a short client timeout.** Set the client's retransmission timeout to
  1 ms, rebuild, run `realistic-network > results/realistic_network_1ms.csv`, then set it
  back to 4 ms.

Then make the figures:

```bash
python3 -m venv .venv
.venv/bin/pip install matplotlib
.venv/bin/python scripts/plot_result.py your_results your_results/figures
```

## Main results

| Scenario | Verdict (10 seeds) | Why |
|---|---|---|
| Honest | SAFE, LIVE | Baseline: about 32 messages per request |
| Silent backup | SAFE, LIVE | About 20% slower: every quorum needs all the other replicas |
| Wrong reply | SAFE, LIVE | The client waits for f + 1 matching replies |
| Flood | SAFE, LIVE | About 2× more messages; the simulator has no CPU model, so no latency cost |
| Equivocation | SAFE, LIVE | The other version never reaches a quorum; replica 3 is left behind for good |
| Silent primary | SAFE, STUCK | No view change |
| Forged request, without the client-signature check | UNSAFE, STUCK | Validity fails: the replicas execute a request no client sent |
| Forged request, with the check | SAFE, STUCK | Detected, but not recovered (no view change) |
| Equivocation-stuck | SAFE, STUCK | Neither version reaches a quorum |

On the realistic network, the `ideal`, `jitter`, `duplicates` and `partition` profiles are LIVE in every run. 
Message loss can stop a run, even at 0.1%, because replicas do not retransmit and there is no state transfer. 
With a 1 ms client timeout, the partition runs were STUCK: the replicas executed every request, but the clients gave up too early.

The exact numbers are in `results/figures/summary.md`.

## Limitations

- No view change, checkpoints, state transfer or retransmission between replicas.
- The simulator has no CPU or bandwidth model: rejecting a bad message costs no time.
- Only tested with f = 1 (n = 4).
- The attack scenarios use one client, so the equivocation uses an older, genuine request
  rather than a new request from a second client.

## References

1. M. Castro and B. Liskov. *Practical Byzantine Fault Tolerance.* In Proceedings of the 3rd Symposium on Operating Systems Design and Implementation (OSDI), pages 173–186, 1999. [PDF](https://pmg.csail.mit.edu/papers/osdi99.pdf)
2. G. S. Veronese, M. Correia, A. N. Bessani, L. C. Lung and P. Verissimo. *Efficient Byzantine Fault-Tolerance.* IEEE Transactions on Computers, 62(1):16–30, 2013. [doi:10.1109/TC.2011.221](https://doi.org/10.1109/TC.2011.221)
3. J. Hellings. *Introductions5 PBFT.* CAS 720 course notes, McMaster University, Fall 2026.
4. F. Denis and contributors. *libsodium: a modern, portable, easy-to-use crypto library.* <https://libsodium.org>
5. Google. *GoogleTest: Google's C++ testing and mocking framework.* <https://github.com/google/googletest>