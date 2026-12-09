//
// Created by sam on 08/12/2026.
//

#include "realistic_network.h"
#include "experiments/realistic_network.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "check/checker.h"
#include "crypto/sodiumSigner.h"
#include "protocol/client.h"
#include "protocol/replica.h"
#include "sim/deliveryPolicy.h"
#include "sim/simulator.h"

namespace
{
    constexpr std::uint64_t kForever = std::numeric_limits<std::uint64_t>::max();

    constexpr std::uint64_t kF = 1;                   // n = 3f + 1 = 4 (2 for n = 7)
    constexpr std::uint32_t kClients = 3;
    constexpr std::uint64_t kRequestsPerClient = 100;
    constexpr std::uint32_t kFirstClientId = 100;
    constexpr std::uint64_t kSeeds = 10;

    struct NetworkProfile
    {
        std::string name;
        double spikeProbability = 0;     // a message waits in a queue
        std::uint64_t spikeMin = 0;      // for an extra delay between spikeMin
        std::uint64_t spikeMax = 0;      // and spikeMax microseconds
        double duplicateProbability = 0; // a message arrives twice
        double dropProbability = 0;      // a message is lost
        bool partition = false;          // one replica is cut off
        std::uint32_t isolated = 0;
        std::uint64_t partitionStart = 0;
        std::uint64_t partitionEnd = 0;
    };

    // Decides the fate of every message (client <-> replica and replica <-> replica).
    class RealisticPolicy : public DeliveryPolicy
    {
    private:
        NetworkProfile profile;
        std::mt19937_64 rng;
        std::uint64_t dropped = 0;
        std::uint64_t duplicated = 0;
        std::uint64_t spiked = 0;

        bool chance(const double probability)
        {
            return std::uniform_real_distribution<double>(0.0, 1.0)(rng) < probability;
        }

        std::uint64_t extraDelay()
        {
            if (!chance(profile.spikeProbability)) return 0;
            spiked++;
            return std::uniform_int_distribution<std::uint64_t>(profile.spikeMin, profile.spikeMax)(rng);
        }

    public:
        RealisticPolicy(NetworkProfile p, const std::uint64_t seed) : profile(std::move(p)), rng(seed)
        {
        }

        std::vector<std::uint64_t> decide(const Message& m, const std::uint64_t now) override
        {
            const bool cutOff = profile.partition && now >= profile.partitionStart && now < profile.partitionEnd
                                && (m.sender == profile.isolated || m.receiver == profile.isolated);
            if (cutOff || chance(profile.dropProbability))
            {
                dropped++;
                return {}; // lost
            }

            std::vector<std::uint64_t> copies = {extraDelay()};
            if (chance(profile.duplicateProbability))
            {
                duplicated++;
                copies.push_back(extraDelay()); // the copy has its own delay: it can arrive first
            }
            return copies;
        }

        [[nodiscard]] std::uint64_t getDropped() const { return dropped; }
        [[nodiscard]] std::uint64_t getDuplicated() const { return duplicated; }
        [[nodiscard]] std::uint64_t getSpiked() const { return spiked; }
    };

    // Sends its next request as soon as the previous one is accepted or abandoned
    // after all its retries (a "closed-loop" client). Every request is written in the
    // RunObservation when it is sent, so the checker knows what was really issued.
    class LoadClient : public Client
    {
    private:
        std::uint32_t clientId;
        std::vector<Request> todo;
        std::size_t next = 0;
        RunObservation& run;

        void sendNextIfFree()
        {
            if (isWaiting() || next >= todo.size()) return;
            run.addIssued(todo[next]);
            sendRequest(todo[next]);
            next++;
        }

    public:
        LoadClient(const std::uint32_t id, Transport& network, Signer& signer, const std::uint64_t f,
                   std::vector<Request> requests, RunObservation& observation)
            : Client(id, network, signer, f), clientId(id), todo(std::move(requests)), run(observation)
        {
        }

        void start() { sendNextIfFree(); }

        void onMessage(const Message& m) override
        {
            Client::onMessage(m);
            sendNextIfFree();
        }

        void onTimer(const std::uint64_t timerId) override
        {
            Client::onTimer(timerId);
            sendNextIfFree();
        }

        [[nodiscard]] std::uint32_t getId() const { return clientId; }
    };

    // one run
    struct RunResult
    {
        Verdict verdict;
        std::size_t issued = 0;
        std::size_t accepted = 0;
        double meanLatency = 0;      // microseconds
        std::uint64_t p95Latency = 0;
        std::uint64_t duration = 0;  // simulated microseconds until the last event
        double throughput = 0;       // accepted requests per simulated second
        std::uint64_t dropped = 0;
        std::uint64_t duplicated = 0;
        std::uint64_t spiked = 0;
        std::uint64_t minExecuted = 0; // the slowest replica
        std::uint64_t maxExecuted = 0; // the fastest one
    };

    std::vector<Request> workload(const std::uint32_t clientId)
    {
        std::vector<Request> requests;
        for (std::uint64_t i = 1; i <= kRequestsPerClient; i++)
        {
            Request r;
            r.clientId = clientId;
            r.requestId = i; // the client numbers its requests 1, 2, 3...
            r.key = "k" + std::to_string((clientId + i) % 5); // 5 keys shared by all clients
            r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
            if (r.op == Operation::Put) r.value = std::to_string(clientId * 1000 + i);
            requests.push_back(r);
        }
        return requests;
    }

    RunResult runOnce(const NetworkProfile& profile, const std::uint64_t seed)
    {
        const std::uint32_t n = 3 * kF + 1;

        RealisticPolicy policy(profile, seed * 7919 + 17);
        Simulator sim(seed, 100, 500);
        sim.setNetworkPolicy(policy);
        sim.setTraceEnabled(false);

        KeyDirectory keys;
        std::vector<std::unique_ptr<SodiumSigner>> signers;

        std::vector<std::unique_ptr<Replica>> replicas;
        for (std::uint32_t id = 0; id < n; id++)
        {
            signers.push_back(std::make_unique<SodiumSigner>(id, keys));
            replicas.push_back(std::make_unique<Replica>(id, sim, kF, *signers.back()));
            sim.addNode(id, *replicas.back());
        }

        RunObservation run;
        std::vector<std::unique_ptr<LoadClient>> clients;
        for (std::uint32_t c = 0; c < kClients; c++)
        {
            const std::uint32_t id = kFirstClientId + c;
            signers.push_back(std::make_unique<SodiumSigner>(id, keys));
            clients.push_back(std::make_unique<LoadClient>(id, sim, *signers.back(), kF, workload(id), run));
            sim.addNode(id, *clients.back());
        }

        // Every key is in the directory now: start all clients together.
        for (const auto& client : clients) client->start();
        sim.run(kForever); // ends when every client has finished (or given up on) all its requests

        RunResult result;
        std::vector<std::uint64_t> latencies;
        for (const auto& client : clients)
        {
            run.addAccepted(client->getId(), client->getResults());
            result.accepted += client->getResults().size();
            latencies.insert(latencies.end(), client->getLatencies().begin(), client->getLatencies().end());
        }
        result.issued = run.issued.size();

        result.minExecuted = std::numeric_limits<std::uint64_t>::max();
        for (std::uint32_t id = 0; id < n; id++)
        {
            run.replicas.push_back(viewOf(*replicas[id], id, false)); // all honest
            result.minExecuted = std::min(result.minExecuted, replicas[id]->getLastExecuted());
            result.maxExecuted = std::max(result.maxExecuted, replicas[id]->getLastExecuted());
        }
        result.verdict = check(run);

        if (!latencies.empty())
        {
            std::sort(latencies.begin(), latencies.end());
            std::uint64_t sum = 0;
            for (const std::uint64_t l : latencies) sum += l;
            result.meanLatency = static_cast<double>(sum) / static_cast<double>(latencies.size());
            result.p95Latency = latencies[(latencies.size() * 95 + 99) / 100 - 1];
        }
        result.duration = sim.now();
        if (result.duration > 0)
        {
            result.throughput = static_cast<double>(result.accepted) * 1e6 / static_cast<double>(result.duration);
        }
        result.dropped = policy.getDropped();
        result.duplicated = policy.getDuplicated();
        result.spiked = policy.getSpiked();
        return result;
    }

    // ---------- the network profiles ----------

    std::vector<NetworkProfile> profiles()
    {
        std::vector<NetworkProfile> all;

        NetworkProfile ideal;              // only the simulator's own 100-600 us delays
        ideal.name = "ideal";
        all.push_back(ideal);

        NetworkProfile jitter;             // 2% of messages wait 0.5-2 ms in a busy queue
        jitter.name = "jitter";
        jitter.spikeProbability = 0.02;
        jitter.spikeMin = 500;
        jitter.spikeMax = 2000;
        all.push_back(jitter);

        NetworkProfile duplicates = jitter; // + 5% of messages arrive twice
        duplicates.name = "duplicates";
        duplicates.duplicateProbability = 0.05;
        all.push_back(duplicates);

        NetworkProfile loss01 = jitter;     // + 0.1% of messages are lost
        loss01.name = "loss-0.1%";
        loss01.duplicateProbability = 0.01;
        loss01.dropProbability = 0.001;
        all.push_back(loss01);

        NetworkProfile loss1 = loss01;      // + 1% of messages are lost
        loss1.name = "loss-1%";
        loss1.dropProbability = 0.01;
        all.push_back(loss1);

        NetworkProfile partition = jitter;  // replica 3 is cut off from 20 ms to 60 ms
        partition.name = "partition";
        partition.partition = true;
        partition.isolated = 3;
        partition.partitionStart = 20'000;
        partition.partitionEnd = 60'000;
        all.push_back(partition);

        return all;
    }
}

int realisticNetwork(std::uint64_t)
{
    std::cout << "profile,seed," << Verdict::csvHeader()
              << ",accepted,issued,mean_latency_us,p95_latency_us,throughput_req_per_s,duration_ms"
              << ",dropped,duplicated,spiked,min_executed,max_executed\n";

    int unsafe = 0;
    for (const NetworkProfile& profile : profiles())
    {
        for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
        {
            const RunResult r = runOnce(profile, seed);
            std::cout << profile.name << ',' << seed << ',' << r.verdict.csv()
                      << ',' << r.accepted << ',' << r.issued
                      << ',' << static_cast<std::uint64_t>(r.meanLatency) << ',' << r.p95Latency
                      << ',' << static_cast<std::uint64_t>(r.throughput) << ',' << r.duration / 1000
                      << ',' << r.dropped << ',' << r.duplicated << ',' << r.spiked
                      << ',' << r.minExecuted << ',' << r.maxExecuted << '\n';

            // Network problems may stop progress.
            // An UNSAFE run would be a bug in the protocol -> print the details.
            if (!r.verdict.safe())
            {
                std::cerr << profile.name << " seed " << seed << ":\n" << r.verdict.report();
                unsafe++;
            }
        }
    }
    return unsafe == 0 ? 0 : 1;
}
