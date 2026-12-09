

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <string>
#include <limits>

#include "crypto/fakeSigner.h"
#include "protocol/replica.h"
#include "sim/node.h"
#include "sim/simulator.h"
#include "kv/kv_store.h"
#include "protocol/message.h"
#include "sim/deliveryPolicy.h"
#include "protocol/client.h"
#include "check/checker.h"
#include "crypto/sodiumSigner.h"
#include "experiments/realistic_network.h"

namespace
{
    constexpr std::uint64_t kForever = std::numeric_limits<std::uint64_t>::max();

    // A node that writes down everything it receives, then (optionally) reacts.
    class ClientNode : public Node
    {
    private:
        std::uint32_t id;
        const Transport& transport;

    public:
        ClientNode(std::uint32_t nodeId, const Transport& network)
            : id(nodeId), transport(network)
        {
        }

        void onMessage(const Message& m) override
        {

        }
        void onTimer(std::uint64_t timerId) override
        {

        }
    };

    Message clientRequest(std::uint32_t client, std::uint64_t requestId)
    {
        Message m;
        m.type = MessageType::REQUEST;
        m.sender = client;
        m.receiver = 0; // the primary in view 0
        m.payload.clientId = client;
        m.payload.requestId = requestId;
        m.payload.op = Operation::Put;
        m.payload.key = "key" + std::to_string(client);
        m.payload.value = std::to_string(requestId);
        FakeSigner signer(client);
        signer.sign(m);
        return m;
    }

    struct System
    {
        Simulator sim;
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};
        Replica r0{0, sim, 1, s0};
        Replica r1{1, sim, 1, s1};
        Replica r2{2, sim, 1, s2};
        Replica r3{3, sim, 1, s3};
        ClientNode c100{100, sim};

        System(std::uint64_t seed, std::uint64_t maxExtraDelay) : sim(seed, 100, maxExtraDelay)
        {
            sim.addNode(0, r0);
            sim.addNode(1, r1);
            sim.addNode(2, r2);
            sim.addNode(3, r3);
            sim.addNode(100, c100);
        }
    };

    struct SystemClient
    {
        Simulator sim;
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};
        Replica r0{0, sim, 1, s0};
        Replica r1{1, sim, 1, s1};
        Replica r2{2, sim, 1, s2};
        Replica r3{3, sim, 1, s3};
        Client c100{100, sim, sc, 1};;

        SystemClient(std::uint64_t seed, std::uint64_t maxExtraDelay) : sim(seed, 100, maxExtraDelay)
        {
            sim.addNode(0, r0);
            sim.addNode(1, r1);
            sim.addNode(2, r2);
            sim.addNode(3, r3);
            sim.addNode(100, c100);
        }
    };

    class SilentPolicy : public DeliveryPolicy
    {
    private:
        std::uint32_t id;

    public:
        explicit SilentPolicy(const std::uint32_t silentId): id(silentId)
        {
        }

        std::vector<std::uint64_t> decide(const Message& message, std::uint64_t now) override
        {
            if (message.sender == id) return {};
            return {0};
        }
    };

    // Mean and p95 latency (microseconds) of the accepted requests.
    std::string latencyColumns(const Client& client)
    {
        std::vector<std::uint64_t> l = client.getLatencies();
        if (l.empty()) return "-,-"; // nothing accepted
        std::sort(l.begin(), l.end());
        std::uint64_t sum = 0;
        for (const std::uint64_t x : l) sum += x;
        const std::uint64_t mean = sum / l.size();
        const std::uint64_t p95 = l[(l.size() * 95 + 99) / 100 - 1];
        return std::to_string(mean) + ',' + std::to_string(p95);
    }

    // Network cost per accepted request -> messages and bytes sent (from the simulator's counters).
    std::string costColumns(const Simulator& sim, const Client& client)
    {
        const std::size_t accepted = client.getResults().size();
        if (accepted == 0) return "0,-,-";
        const Counters& c = sim.getCounters();
        std::ostringstream out;
        out << accepted << ',' << std::fixed << std::setprecision(1)
            << static_cast<double>(c.sent) / accepted << ','
            << static_cast<double>(c.bytesSent) / accepted;
        return out.str();
    }
}

static int normal(const std::uint64_t seed)
{
    // Create the System
    System system(seed, 0);

    // Create the request and send it
    system.sim.send(clientRequest(100, 1));
    system.sim.run(kForever);

    system.sim.printTrace(std::cout);

    return 0;
}

static int silent_backup_little(const std::uint64_t seed)
{
    // Create the System
    SystemClient system(seed, 0);

    // set a Network Policy
    auto policy = SilentPolicy(3);
    system.sim.setNetworkPolicy(policy);

    RunObservation run;

    // Create the request and send it
    Request r = clientRequest(100, 1).payload;
    run.addIssued(r);
    system.c100.sendRequest(r);
    system.sim.run(system.sim.now() + 1'000'000);

    const Replica* replicas[] = {&system.r0, &system.r1, &system.r2, &system.r3};
    for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == 3));   // 3 = the silent replica
    run.addAccepted(100, system.c100.getResults());

    system.sim.printTrace(std::cout);

    std::cout << "\n";

    const Verdict verdict = check(run);
    std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(system.c100)
          << ',' << costColumns(system.sim, system.c100) << '\n';
    if (!verdict.safe() || !verdict.live())
    {
        std::cerr << verdict.report();
    }

    return 0;
}

static int silent_primary_little(const std::uint64_t seed)
{
    // Create the System
    SystemClient system(seed, 0);

    // set a Network Policy
    auto policy = SilentPolicy(0);
    system.sim.setNetworkPolicy(policy);

    RunObservation run;

    // Create the request and send it
    Request r = clientRequest(100, 1).payload;
    run.addIssued(r);
    system.c100.sendRequest(r);
    system.sim.run(system.sim.now() + 1'000'000);

    const Replica* replicas[] = {&system.r0, &system.r1, &system.r2, &system.r3};
    for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == 0));   // 0 = the silent primary
    run.addAccepted(100, system.c100.getResults());

    system.sim.printTrace(std::cout);

    std::cout << "\n";

    const Verdict verdict = check(run);
    std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(system.c100)
          << ',' << costColumns(system.sim, system.c100) << '\n';
    if (!verdict.safe() || !verdict.live())
    {
        std::cerr << verdict.report();
    }


    return 0;
}

// honest runs through the checker: 10 seeds x 100 requests with one CSV line per seed.
// Every line must be SAFE,LIVE,none. The seed argument is ignored.
static int honest_runs(const std::uint64_t)
{
    constexpr std::uint32_t kClientId = 100;
    constexpr std::uint64_t kRequests = 100;
    constexpr std::uint64_t kSeeds = 10;

    std::cout << "seed," << Verdict::csvHeader() << ",mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request\n";
    int bad = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
    {
        Simulator sim(seed, 100, 500);

        // Signer part
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};

        Replica r0{0, sim, 1, s0}, r1{1, sim, 1, s1}, r2{2, sim, 1, s2}, r3{3, sim, 1, s3};
        Client client{kClientId, sim, sc, 1};
        sim.addNode(0, r0);
        sim.addNode(1, r1);
        sim.addNode(2, r2);
        sim.addNode(3, r3);
        sim.addNode(kClientId, client);
        sim.setTraceEnabled(false);

        RunObservation run;
        for (std::uint64_t i = 1; i <= kRequests; i++)
        {
            Request r;
            r.clientId = kClientId;
            r.requestId = i; // the client numbers its requests 1, 2, 3...
            r.key = "k" + std::to_string((seed + i) % 5);
            r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
            if (r.op == Operation::Put) r.value = std::to_string(seed * 1000 + i);
            run.addIssued(r);
            client.sendRequest(r);
            sim.run(kForever);
        }
        const Replica* replicas[] = {&r0, &r1, &r2, &r3};
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, false));
        run.addAccepted(kClientId, client.getResults());

        const Verdict verdict = check(run);
        std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(client) << ',' << costColumns(sim, client) <<'\n';
        if (!verdict.safe() || !verdict.live())
        {
            std::cerr << verdict.report();
            bad++;
        }
    }
    return bad == 0 ? 0 : 1;
}

static int silent_backup(const std::uint64_t)
{
    constexpr std::uint32_t kClientId = 100;
    constexpr std::uint64_t kRequests = 100;
    constexpr std::uint64_t kSeeds = 10;

    std::cout << "seed," << Verdict::csvHeader() << ",mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request\n";
    int bad = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
    {
        Simulator sim(seed, 100, 500);

        // Signer part
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};

        Replica r0{0, sim, 1, s0}, r1{1, sim, 1, s1}, r2{2, sim, 1, s2}, r3{3, sim, 1, s3};
        Client client{kClientId, sim, sc, 1};
        sim.addNode(0, r0);
        sim.addNode(1, r1);
        sim.addNode(2, r2);
        sim.addNode(3, r3);
        sim.addNode(kClientId, client);
        sim.setTraceEnabled(false);

        // Attack
        SilentPolicy policy(3);
        sim.setNetworkPolicy(policy);

        RunObservation run;
        for (std::uint64_t i = 1; i <= kRequests; i++)
        {
            Request r;
            r.clientId = kClientId;
            r.requestId = i; // the client numbers its requests 1, 2, 3...
            r.key = "k" + std::to_string((seed + i) % 5);
            r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
            if (r.op == Operation::Put) r.value = std::to_string(seed * 1000 + i);
            run.addIssued(r);
            client.sendRequest(r);
            sim.run(kForever);
        }
        const Replica* replicas[] = {&r0, &r1, &r2, &r3};
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == 3));
        run.addAccepted(kClientId, client.getResults());

        const Verdict verdict = check(run);
        std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(client)
          << ',' << costColumns(sim, client) << '\n';
        if (!verdict.safe() || !verdict.live())
        {
            std::cerr << verdict.report();
            bad++;
        }
    }
    return bad == 0 ? 0 : 1;
}

static int silent_primary(const std::uint64_t)
{
    constexpr std::uint32_t kClientId = 100;
    constexpr std::uint64_t kRequests = 100;
    constexpr std::uint64_t kSeeds = 10;

    std::cout << "seed," << Verdict::csvHeader() << ",mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request\n";
    int bad = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
    {
        Simulator sim(seed, 100, 500);

        // Signer part
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};

        Replica r0{0, sim, 1, s0}, r1{1, sim, 1, s1}, r2{2, sim, 1, s2}, r3{3, sim, 1, s3};
        Client client{kClientId, sim, sc, 1};
        sim.addNode(0, r0);
        sim.addNode(1, r1);
        sim.addNode(2, r2);
        sim.addNode(3, r3);
        sim.addNode(kClientId, client);
        sim.setTraceEnabled(false);

        // Attack
        SilentPolicy policy(0);
        sim.setNetworkPolicy(policy);

        RunObservation run;
        for (std::uint64_t i = 1; i <= kRequests; i++)
        {
            Request r;
            r.clientId = kClientId;
            r.requestId = i; // the client numbers its requests 1, 2, 3...
            r.key = "k" + std::to_string((seed + i) % 5);
            r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
            if (r.op == Operation::Put) r.value = std::to_string(seed * 1000 + i);
            run.addIssued(r);
            client.sendRequest(r);
            sim.run(kForever);
        }
        const Replica* replicas[] = {&r0, &r1, &r2, &r3};
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == 0));
        run.addAccepted(kClientId, client.getResults());

        const Verdict verdict = check(run);
        std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(client)
          << ',' << costColumns(sim, client) << '\n';
        if (!verdict.safe() || !verdict.live())
        {
            std::cerr << verdict.report();
            bad++;
        }
    }
    return bad == 0 ? 0 : 1;
}


static int wrong_reply_attack(const std::uint64_t)
{
    constexpr std::uint32_t kClientId = 100;
    constexpr std::uint64_t kRequests = 100;
    constexpr std::uint64_t kSeeds = 10;

    std::cout << "seed," << Verdict::csvHeader() << ",mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request\n";
    int bad = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
    {
        Simulator sim(seed, 100, 500);

        // Signer part
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};

        Replica r0{0, sim, 1, s0}, r1{1, sim, 1, s1}, r2{2, sim, 1, s2}, r3{3, sim, 1, s3};
        Client client{kClientId, sim, sc, 1};
        sim.addNode(0, r0);
        sim.addNode(1, r1);
        sim.addNode(2, r2);
        sim.addNode(3, r3);
        sim.addNode(kClientId, client);
        sim.setTraceEnabled(false);

        r2.setEvilMode(EvilMode::WrongReply);

        RunObservation run;
        for (std::uint64_t i = 1; i <= kRequests; i++)
        {
            Request r;
            r.clientId = kClientId;
            r.requestId = i; // the client numbers its requests 1, 2, 3...
            r.key = "k" + std::to_string((seed + i) % 5);
            r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
            if (r.op == Operation::Put) r.value = std::to_string(seed * 1000 + i);
            run.addIssued(r);
            client.sendRequest(r);
            sim.run(kForever);
        }
        const Replica* replicas[] = {&r0, &r1, &r2, &r3};
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == 2));
        run.addAccepted(kClientId, client.getResults());

        const Verdict verdict = check(run);
        std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(client)
          << ',' << costColumns(sim, client) << '\n';
        if (!verdict.safe() || !verdict.live())
        {
            std::cerr << verdict.report();
            bad++;
        }
    }
    return bad == 0 ? 0 : 1;
}

static int forged_request_attack(const std::uint64_t)
{
    constexpr std::uint32_t kClientId = 100;
    constexpr std::uint64_t kRequests = 100;
    constexpr std::uint64_t kSeeds = 10;

    std::cout << "seed," << Verdict::csvHeader() << ",mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request\n";
    int bad = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
    {
        Simulator sim(seed, 100, 500);

        // Signer part
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};

        Replica r0{0, sim, 1, s0}, r1{1, sim, 1, s1}, r2{2, sim, 1, s2}, r3{3, sim, 1, s3};
        Client client{kClientId, sim, sc, 1};
        sim.addNode(0, r0);
        sim.addNode(1, r1);
        sim.addNode(2, r2);
        sim.addNode(3, r3);
        sim.addNode(kClientId, client);
        sim.setTraceEnabled(false);

        r0.setEvilMode(EvilMode::ForgedRequest);

        RunObservation run;
        for (std::uint64_t i = 1; i <= kRequests; i++)
        {
            Request r;
            r.clientId = kClientId;
            r.requestId = i; // the client numbers its requests 1, 2, 3...
            r.key = "k" + std::to_string((seed + i) % 5);
            r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
            if (r.op == Operation::Put) r.value = std::to_string(seed * 1000 + i);
            run.addIssued(r);
            client.sendRequest(r);
            sim.run(kForever);
        }
        const Replica* replicas[] = {&r0, &r1, &r2, &r3};
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == 0));
        run.addAccepted(kClientId, client.getResults());

        const Verdict verdict = check(run);
        std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(client)
          << ',' << costColumns(sim, client) << '\n';
        if (!verdict.safe() || !verdict.live())
        {
            std::cerr << verdict.report();
            bad++;
        }
    }
    return bad == 0 ? 0 : 1;
}

static int flood_attack(const std::uint64_t)
{
    constexpr std::uint32_t kClientId = 100;
    constexpr std::uint64_t kRequests = 100;
    constexpr std::uint64_t kSeeds = 10;

    std::cout << "seed," << Verdict::csvHeader() << ",mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request\n";
    int bad = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
    {
        Simulator sim(seed, 100, 500);

        // Signer part
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};

        Replica r0{0, sim, 1, s0}, r1{1, sim, 1, s1}, r2{2, sim, 1, s2}, r3{3, sim, 1, s3};
        Client client{kClientId, sim, sc, 1};
        sim.addNode(0, r0);
        sim.addNode(1, r1);
        sim.addNode(2, r2);
        sim.addNode(3, r3);
        sim.addNode(kClientId, client);
        sim.setTraceEnabled(false);

        r2.setEvilMode(EvilMode::FloodInvalidMessages);

        RunObservation run;
        for (std::uint64_t i = 1; i <= kRequests; i++)
        {
            Request r;
            r.clientId = kClientId;
            r.requestId = i; // the client numbers its requests 1, 2, 3...
            r.key = "k" + std::to_string((seed + i) % 5);
            r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
            if (r.op == Operation::Put) r.value = std::to_string(seed * 1000 + i);
            run.addIssued(r);
            client.sendRequest(r);
            sim.run(kForever);
        }
        const Replica* replicas[] = {&r0, &r1, &r2, &r3};
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == 2 || id == 1));
        run.addAccepted(kClientId, client.getResults());

        const Verdict verdict = check(run);
        std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(client)
                  << ',' << costColumns(sim, client) << '\n';
        if (!verdict.safe() || !verdict.live())
        {
            std::cerr << verdict.report();
            bad++;
        }
    }
    return bad == 0 ? 0 : 1;
}

static int equivocation_attack(const std::uint64_t)
{
    constexpr std::uint32_t kClientId = 100;
    constexpr std::uint64_t kRequests = 100;
    constexpr std::uint64_t kSeeds = 10;

    std::cout << "seed," << Verdict::csvHeader() << ",mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request\n";
    int bad = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
    {
        Simulator sim(seed, 100, 500);

        // Signer part
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};

        Replica r0{0, sim, 1, s0}, r1{1, sim, 1, s1}, r2{2, sim, 1, s2}, r3{3, sim, 1, s3};
        Client client{kClientId, sim, sc, 1};
        sim.addNode(0, r0);
        sim.addNode(1, r1);
        sim.addNode(2, r2);
        sim.addNode(3, r3);
        sim.addNode(kClientId, client);
        sim.setTraceEnabled(false);

        r0.setEvilMode(EvilMode::Equivocation);

        RunObservation run;
        for (std::uint64_t i = 1; i <= kRequests; i++)
        {
            Request r;
            r.clientId = kClientId;
            r.requestId = i; // the client numbers its requests 1, 2, 3...
            r.key = "k" + std::to_string((seed + i) % 5);
            r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
            if (r.op == Operation::Put) r.value = std::to_string(seed * 1000 + i);
            run.addIssued(r);
            client.sendRequest(r);
            sim.run(kForever);
        }
        const Replica* replicas[] = {&r0, &r1, &r2, &r3};
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == 0));
        run.addAccepted(kClientId, client.getResults());

        const Verdict verdict = check(run);
        std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(client)
          << ',' << costColumns(sim, client) << '\n';
        if (!verdict.safe() || !verdict.live())
        {
            std::cerr << verdict.report();
            bad++;
        }
        std::cerr << "  lastExecuted: r1=" << r1.getLastExecuted() << " r2=" << r2.getLastExecuted()
          << " r3=" << r3.getLastExecuted() << '\n';
    }
    return bad == 0 ? 0 : 1;
}

static int equivocation_stuck_attack(const std::uint64_t)
{
    constexpr std::uint32_t kClientId = 100;
    constexpr std::uint64_t kRequests = 100;
    constexpr std::uint64_t kSeeds = 10;

    std::cout << "seed," << Verdict::csvHeader() << ",mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request\n";
    int bad = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
    {
        Simulator sim(seed, 100, 500);

        // Signer part
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};

        Replica r0{0, sim, 1, s0}, r1{1, sim, 1, s1}, r2{2, sim, 1, s2}, r3{3, sim, 1, s3};
        Client client{kClientId, sim, sc, 1};
        sim.addNode(0, r0);
        sim.addNode(1, r1);
        sim.addNode(2, r2);
        sim.addNode(3, r3);
        sim.addNode(kClientId, client);
        sim.setTraceEnabled(false);

        r0.setEvilMode(EvilMode::EquivocationStuck);

        RunObservation run;
        for (std::uint64_t i = 1; i <= kRequests; i++)
        {
            Request r;
            r.clientId = kClientId;
            r.requestId = i; // the client numbers its requests 1, 2, 3...
            r.key = "k" + std::to_string((seed + i) % 5);
            r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
            if (r.op == Operation::Put) r.value = std::to_string(seed * 1000 + i);
            run.addIssued(r);
            client.sendRequest(r);
            sim.run(kForever);
        }
        const Replica* replicas[] = {&r0, &r1, &r2, &r3};
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == 0));
        run.addAccepted(kClientId, client.getResults());

        const Verdict verdict = check(run);
        std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(client)
          << ',' << costColumns(sim, client) << '\n';
        if (!verdict.safe() || !verdict.live())
        {
            std::cerr << verdict.report();
            bad++;
        }
    }
    return bad == 0 ? 0 : 1;
}



using Command = int (*)(std::uint64_t);

int main(const int argc, char* argv[])
{
    const std::map<std::string, Command> commands = {
        {"normal", normal},
        {"silent-backup", silent_backup},
        {"silent-primary", silent_primary},
        {"honest-runs", honest_runs},
        {"wrong-reply-attack", wrong_reply_attack},
        {"forged-request-attack", forged_request_attack},
        {"flood-attack", flood_attack},
        {"equivocation-attack", equivocation_attack},
        {"equivocation-stuck-attack", equivocation_stuck_attack},
        {"realistic-network", realisticNetwork},
        {"silent-backup-little", silent_backup_little},
        {"silent-primary-little", silent_primary_little},
    };

    if (argc < 2 || !commands.contains(argv[1]))
    {
        std::cerr << "usage tool <command>\ncommands:";
        for (const auto& [name, command] : commands)
        {
            std::cerr << ' ' << name;
        }
        std::cerr << '\n';
        return 1;
    }

    // Retrieve the argument
    constexpr std::string_view prefix = "--seed=";
    std::uint64_t seed = 0;
    if (argc == 3)
    {
        const std::string_view arg(argv[2]);
        if (arg.rfind(prefix, 0) == 0)
        {
            // Checks if arg starts with "--seed="
            std::string_view seed_string = arg.substr(prefix.size());

            try {
                // Convert the extracted string view to an integer
                seed = std::stoi(std::string(seed_string));
            } catch (const std::exception& e) {
                std::cerr << "Error: Invalid seed value '" << seed_string << "'\n";
                return 1;
            }
        }
    } else
    {
        seed = 42;
    }
    return commands.at(argv[1])(seed);
}
