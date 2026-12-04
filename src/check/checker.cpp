#include "checker.h"

#include <algorithm>
#include <optional>
#include <set>
#include <sstream>


// ---------- RunObservation ----------
void RunObservation::addIssued(const Request& request)
{
    issued.insert_or_assign({request.clientId, request.requestId}, request);
}

void RunObservation::addAccepted(std::uint32_t clientId, const std::map<std::uint64_t, Result>& results)
{
    for (const auto& [requestId, result] : results)
    {
        accepted.insert_or_assign({clientId, requestId}, result);
    }
}

ReplicaView viewOf(const Replica& replica, const std::uint32_t id, const bool evil)
{
    ReplicaView v;
    v.id = id;
    v.evil = evil;
    v.lastExecuted = replica.getLastExecuted();
    v.ledger = replica.getLedger();
    v.stateDigest = replica.getKVStore().digest();
    return v;
}


// --------------- Verdict ---------------------

bool isSafetyInvariant(const Invariant invariant)
{
    return invariant != Invariant::Progress;
}

static std::string toString(const Invariant invariant)
{
    switch (invariant)
    {
    case Invariant::Agreement: return "Agreement";
    case Invariant::SameState: return "SameState";
    case Invariant::Validity: return "Validity";
    case Invariant::ExactlyOnce: return "ExactlyOnce";
    case Invariant::CorrectAnswer: return "CorrectAnswer";
    case Invariant::Progress: return "Progress";
    }
    return "?";
}

// Check that there is no Safety violation
bool Verdict::safe() const
{
    return std::none_of(violations.begin(), violations.end(), [](const Violation& v) {return isSafetyInvariant(v.invariant);});
}

// Check that there is no liveness violation
bool Verdict::live() const
{
    return std::none_of(violations.begin(), violations.end(), [](const Violation& v) {return v.invariant == Invariant::Progress;});
}

std::string Verdict::csvHeader()
{
    return "safety,liveness,failed";
}

std::string Verdict::csv() const
{
    // distinct failed invariants, in the order they were found
    std::vector<Invariant> failed;
    for (const Violation& v : violations)
    {
        if (std::find(failed.begin(), failed.end(), v.invariant) == failed.end()) failed.push_back(v.invariant);
    }
    std::string names;
    for (const Invariant i : failed)
    {
        if (!names.empty()) names += '|';
        names += toString(i);
    }
    if (names.empty()) names = "none";
    return std::string(safe() ? "SAFE" : "UNSAFE") + "," + (live() ? "LIVE" : "STUCK") + "," + names;
}

std::string Verdict::report() const
{
    std::ostringstream out;
    out << (safe() ? "SAFE" : "UNSAFE") << ' ' << (live() ? "LIVE" : "STUCK") << '\n';
    for (const Violation& v : violations)
    {
        out << "  " << toString(v.invariant) << ": " << v.detail << '\n';
    }
    return out.str();
}

// --------------- Helpers --------------------
namespace
{
    // Set of ONLY correct replicas
    std::vector<const ReplicaView*> correctReplicas(const RunObservation& run)
    {
        std::vector<const ReplicaView*> result;
        for (const ReplicaView& r : run.replicas)
        {
            if (!r.evil) result.push_back(&r);
        }
        return result;
    }

    // The request decided at 'seq', or nothing (not decided yet, or a skipped duplicate).
    std::optional<Request> decidedAt(const ReplicaView& r, const std::uint64_t seq)
    {
        if (seq > r.lastExecuted) return std::nullopt;
        const auto it = r.ledger.find(seq);
        if (it == r.ledger.end()) return std::nullopt;
        return it->second;
    }

    std::string describe(const Request& r)
     {
         return "(client " + std::to_string(r.clientId) + ", req " + std::to_string(r.requestId) +
                ", " + (r.op == Operation::Put ? "put " : "get ") + r.key +
                (r.op == Operation::Put ? "=" + r.value : "") + ")";
     }

    std::string describe(const std::optional<Request>& r)
     {
         return r ? describe(*r) : "(nothing)";
     }

     std::string describe(const Result& r)
     {
         return "status " + std::to_string(static_cast<int>(r.status)) + " value '" + r.value + "'";
     }
}



// ----------- Checker ----------------

// no 2 correct replicas decide different requests at the same seq
std::vector<Violation> checkAgreement(const RunObservation& r)
{
    std::vector<Violation> violations;
    // We compare the correct replica one by one
    const auto correct = correctReplicas(r);
    for (std::size_t i = 0; i < correct.size(); i++)
    {
        for (std::size_t j = i+1; j < correct.size(); j++)
        {
            const ReplicaView& a = *correct[i];
            const ReplicaView& b = *correct[j];

            // We compare slot that both have decided
            const std::uint64_t common = std::min(a.lastExecuted, b.lastExecuted);
            for (std::uint64_t seq = 1; seq <= common; seq++)
            {
                const auto ra = decidedAt(a, seq);
                const auto rb = decidedAt(b, seq);
                if (ra != rb)
                {
                    violations.push_back({
                        .invariant = Invariant::Agreement,
                        .detail = "seq " + std::to_string(seq) + ": replica " +
                            std::to_string(a.id) + " decided " + describe(ra) +
                            " but replica " + std::to_string(b.id) + " decided " + describe(rb)
                    });
                    break; // one violation per pair is enough
                }
            }
        }
    }
    return violations;
}

// Correct replicas at the same point have the same digest
std::vector<Violation> checkSameState(const RunObservation& r)
{
    std::vector<Violation> violations;
    const auto correct = correctReplicas(r);
    for (std::size_t i = 0; i < correct.size(); i++)
    {
        for (std::size_t j = i+1; j < correct.size(); j++)
        {
            const ReplicaView& a = *correct[i];
            const ReplicaView& b = *correct[j];
            if (a.lastExecuted == b.lastExecuted /*Same point*/ && a.stateDigest != b.stateDigest)
            {
                violations.push_back({
                    .invariant = Invariant::SameState,
                    .detail = "replicas " + std::to_string(a.id) + " and " + std::to_string(b.id) +
                            " both executed up to seq " + std::to_string(a.lastExecuted) +
                            " but their store digests differ"
                });
            }
        }
    }
    return violations;
}

// For each executed request, look if it is what the client issued
std::vector<Violation> checkValidity(const RunObservation& r)
{
    std::vector<Violation> violations;
    const auto correct = correctReplicas(r);
    for (const ReplicaView* replica : correct)
    {
        for (const auto& [seq, request] : replica->ledger)
        {
            if (seq > replica->lastExecuted) continue;
            const auto it = r.issued.find({request.clientId, request.requestId});
            if (it == r.issued.end())
            {
                violations.push_back({
                    .invariant = Invariant::Validity,
                    .detail = "replica " + std::to_string(replica->id) + " executed " +
                                describe(request) + " at seq " + std::to_string(seq) +
                                ": no client sent it"
                });
            } else if (!(it->second == request))
            {
                violations.push_back({
                    .invariant = Invariant::Validity,
                    .detail = "replica " + std::to_string(replica->id) + " executed " +
                                describe(request) + " at seq " + std::to_string(seq) +
                                ": it differs from what the client sent " + describe(it->second)
                });
            }
        }
    }
    return violations;
}

// no (client, requestId) is executed twice by the same correct replica
std::vector<Violation> checkExactlyOnce(const RunObservation& r)
{
    std::vector<Violation> violations;
    for (const ReplicaView* replica : correctReplicas(r))
    {
        std::map<RequestKey, std::uint64_t> firstSeq;
        for (const auto& [seq, request] : replica->ledger)
        {
            if (seq > replica->lastExecuted) continue;
            const auto [it, inserted] = firstSeq.insert({{request.clientId, request.requestId}, seq});
            if (!inserted)
            {
                violations.push_back({
                    .invariant = Invariant::ExactlyOnce,
                    .detail = "replica " + std::to_string(replica->id) + " executed " +
                                describe(request) + " at seq " + std::to_string(it->second) +
                                " and again at seq " + std::to_string(seq)
                });
            }
        }
    }
    return violations;
}

// Every result the client accepted must be the reference result
std::vector<Violation> checkCorrectAnswer(const RunObservation& r)
{
    std::vector<Violation> violations;
    const auto correct = correctReplicas(r);
    if (correct.empty()) return violations;

    // The replica that has executed the most requests
    const ReplicaView* referenceReplica = *std::max_element(correct.begin(), correct.end(),
         [](const ReplicaView* a, const ReplicaView* b) { return a->lastExecuted < b->lastExecuted; });

    KVStore store;
    std::map<RequestKey, Result> expected;
    for (std::uint64_t seq = 1; seq <= referenceReplica->lastExecuted; seq++)
    {
        const auto request = decidedAt(*referenceReplica, seq);
        if (!request) continue; // skipped duplicate
        expected.insert_or_assign({request->clientId, request->requestId}, store.execute((*request)));
    }

    for (const auto& [key, result] : r.accepted)
    {
        const std::string who = "(client " + std::to_string(key.first) + ", req " + std::to_string(key.second) + ")";
        const auto it = expected.find(key);
        if (it == expected.end())
        {
            violations.push_back({
                    .invariant = Invariant::CorrectAnswer,
                    .detail = "client accepted a result for " + who + " but no correct replica executed it"
                });
        }
        else if (!(it->second == result))
        {
            violations.push_back({
                    .invariant = Invariant::CorrectAnswer,
                    .detail = "client accepted " + describe(result) + " for " + who +
                            " but the reference store gives " + describe(it->second)
                });
        }
    }
    return violations;
}


// Every issued request was accepted
std::vector<Violation> checkProgress(const RunObservation& r)
{
    std::vector<Violation> violations;
    std::size_t missing = 0;
    std::optional<RequestKey> first;
    for (const auto& [key, request] : r.issued)
     {
         if (!r.accepted.contains(key))
         {
             if (!first) first = key;
             missing++;
         }
     }
    if (missing > 0)
     {
         violations.push_back({
             .invariant = Invariant::Progress,
             .detail = std::to_string(missing) + " of " + std::to_string(r.issued.size()) +
                        " requests never accepted (first: client " + std::to_string(first->first) +
                        ", req " + std::to_string(first->second) + ")"
             });
     }
    return violations;
}


Verdict check(const RunObservation& r)
{
    Verdict verdict;
    for (auto* fn : {&checkAgreement, &checkSameState, &checkValidity, &checkExactlyOnce, &checkCorrectAnswer, &checkProgress})
    {
        auto found = fn(r);
        verdict.violations.insert(verdict.violations.end(), found.begin(), found.end());
    }
    return verdict;
}

