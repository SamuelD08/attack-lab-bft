

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <string>
#include <limits>
#include <sstream>
#include <cstdint>
#include <string_view>
#include <optional>
#include <vector>

#include "protocol/replica.h"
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
    constexpr std::uint32_t kClientId = 100;
    constexpr std::uint64_t kRequests = 100;
    constexpr std::uint64_t kSeeds = 10;
    constexpr std::uint64_t kF = 1;

    struct SystemClient
    {
        Simulator sim;
        KeyDirectory keys;
        SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{kClientId, keys};
        Replica r0{0, sim, kF, s0};
        Replica r1{1, sim, kF, s1};
        Replica r2{2, sim, kF, s2};
        Replica r3{3, sim, kF, s3};
        Client c100{kClientId, sim, sc, kF};

        SystemClient(std::uint64_t seed, std::uint64_t maxExtraDelay) : sim(seed, 100, maxExtraDelay)
        {
            sim.addNode(0, r0);
            sim.addNode(1, r1);
            sim.addNode(2, r2);
            sim.addNode(3, r3);
            sim.addNode(kClientId, c100);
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

        std::vector<std::uint64_t> decide(const Message& message, std::uint64_t) override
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

    // The different scenario

    struct Scenario {
        std::optional<std::uint32_t> evilReplica; // ignored by the checker
        std::optional<EvilMode> mode; // its evil mode
        bool silent = false; // true -> the network drops its messages
        bool printLastExecuted = false; // for equivocation
    };


    Request workloadRequest(std::uint64_t seed, std::uint64_t i)
    {
        Request r;
        r.clientId = kClientId;
        r.requestId = i; // the client numbers its requests 1, 2, 3...
        r.key = "k" + std::to_string((seed + i) % 5);
        r.op = (i % 3 == 0) ? Operation::Get : Operation::Put;
        if (r.op == Operation::Put) r.value = std::to_string(seed * 1000 + i);
        return r;
    }

    int runScenario(const Scenario& scenario)
    {
        std::cout << "seed," << Verdict::csvHeader() << ",mean_latency_us,p95_latency_us,accepted,messages_per_request,bytes_per_request\n";
        int bad = 0;
        for (std::uint64_t seed = 1; seed <= kSeeds; seed++)
        {
            Simulator sim(seed, 100, 500);

            // Signer part
            KeyDirectory keys;
            SodiumSigner s0{0, keys}, s1{1, keys}, s2{2, keys}, s3{3, keys}, sc{100, keys};

            Replica r0{0, sim, kF, s0}, r1{1, sim, kF, s1}, r2{2, sim, kF, s2}, r3{3, sim, kF, s3};
            Client client{kClientId, sim, sc, kF};
            sim.addNode(0, r0);
            sim.addNode(1, r1);
            sim.addNode(2, r2);
            sim.addNode(3, r3);
            sim.addNode(kClientId, client);
            sim.setTraceEnabled(false);

            // Apply the scenario: an evil mode on one replica, or a network that drops its messages.
            Replica* replicas[] = {&r0, &r1, &r2, &r3};
            SilentPolicy policy(scenario.evilReplica.value_or(0)); // declared here: it must live during the run
            if (scenario.evilReplica)
            {
                if (scenario.mode) replicas[*scenario.evilReplica]->setEvilMode(*scenario.mode);
                if (scenario.silent) sim.setNetworkPolicy(policy);
            }

            RunObservation run;
            for (std::uint64_t i = 1; i <= kRequests; i++)
            {
                Request r = workloadRequest(seed, i);
                run.addIssued(r);
                client.sendRequest(r);
                sim.run(kForever);
            }
            for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, scenario.evilReplica == id));
            run.addAccepted(kClientId, client.getResults());

            const Verdict verdict = check(run);
            std::cout << seed << ',' << verdict.csv() << ',' << latencyColumns(client) << ',' << costColumns(sim, client) <<'\n';
            if (!verdict.safe() || !verdict.live())
            {
                std::cerr << verdict.report();
                bad++;
            }
            if (scenario.printLastExecuted)
            {
                std::cerr << "  lastExecuted: r1=" << r1.getLastExecuted() << " r2=" << r2.getLastExecuted()
                          << " r3=" << r3.getLastExecuted() << '\n';
            }
        }
        return bad == 0 ? 0 : 1;
    }

    // The single request of the "little" scenarios.
    Request littleRequest()
    {
        Request r;
        r.clientId = kClientId;
        r.requestId = 1;
        r.op = Operation::Put;
        r.key = "key" + std::to_string(kClientId);
        r.value = "1";
        return r;
    }

    int runLittle(const std::uint64_t seed, std::optional<std::uint32_t> idEvil)
    {
        // Create the System
        SystemClient system(seed, 0);

        // set a Network Policy
        SilentPolicy policy(idEvil.value_or(0));
        if (idEvil) system.sim.setNetworkPolicy(policy);

        RunObservation run;

        // Create the request and send it
        Request r = littleRequest();
        run.addIssued(r);
        system.c100.sendRequest(r);
        system.sim.run(system.sim.now() + 1'000'000);

        const Replica* replicas[] = {&system.r0, &system.r1, &system.r2, &system.r3};
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(viewOf(*replicas[id], id, id == idEvil));
        run.addAccepted(kClientId, system.c100.getResults());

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
}

static int normal(const std::uint64_t seed) { return runLittle(seed, std::nullopt); }
static int silent_backup_little(const std::uint64_t seed) { return runLittle(seed, 3); }
static int silent_primary_little(const std::uint64_t seed) { return runLittle(seed, 0); }

static int honest_runs(std::uint64_t) { return runScenario({}); }
static int silent_backup(std::uint64_t) { return runScenario({3, std::nullopt, true}); }
static int silent_primary(std::uint64_t) { return runScenario({0, std::nullopt, true}); }
static int wrong_reply_attack(std::uint64_t) { return runScenario({2, EvilMode::WrongReply}); }
static int forged_request_attack(std::uint64_t) { return runScenario({0, EvilMode::ForgedRequest}); }
static int flood_attack(std::uint64_t) { return runScenario({2, EvilMode::FloodInvalidMessages}); }
static int equivocation_attack(std::uint64_t) { return runScenario({0, EvilMode::Equivocation, false, true}); }
static int equivocation_stuck_attack(std::uint64_t) { return runScenario({0, EvilMode::EquivocationStuck}); }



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
        std::cerr << "usage: attack_lab_bft <command> [--seed=N]\ncommands:";
        for (const auto& [name, command] : commands)
        {
            std::cerr << ' ' << name;
        }
        std::cerr << '\n';
        return 1;
    }

    // Retrieve the argument
    constexpr std::string_view prefix = "--seed=";
    std::uint64_t seed = 42;
    if (argc >= 3)
    {
        const std::string_view arg(argv[2]);
        if (argc > 3 || arg.rfind(prefix, 0) != 0)   // too many arguments, or not "--seed=..."
        {
            std::cerr << "usage: attack_lab_bft <command> [--seed=N]\n";
            return 1;
        }
        try
        {
            seed = std::stoull(std::string(arg.substr(prefix.size())));
        }
        catch (const std::exception&)
        {
            std::cerr << "Error: invalid seed value '" << arg.substr(prefix.size()) << "'\n";
            return 1;
        }
    }
    return commands.at(argv[1])(seed);
}
