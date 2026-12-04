//
// Invariant checker: judges one finished run.
// It knows which replicas were evil (the protocol does not), and it only
// looks at the CORRECT replicas when it checks safety.
//

#ifndef ATTACK_LAB_BFT_CHECKER_H
#define ATTACK_LAB_BFT_CHECKER_H
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kv/kv_store.h"
#include "protocol/replica.h"

// The checker is not a class because it has no state.
// So it is only composed of free function

// This is the view of one replica, we don't need all Replica Informations
struct ReplicaView
{
    std::uint32_t id = 0;
    bool evil = false;
    std::uint64_t lastExecuted = 0;
    std::map<std::uint64_t, Request> ledger; // (seq, Request)
    Digest stateDigest{};
};

using RequestKey = std::pair<std::uint32_t, std::uint64_t>; // key = (clientId, requestId)

// All the information about 1 run
struct RunObservation
{
    std::vector<ReplicaView> replicas;
    // must catch each request sent by client
    std::map<RequestKey, Request> issued;
    // must catch each request accepted by client
    std::map<RequestKey, Result> accepted;

    // adding functions
    void addIssued(const Request& request);
    void addAccepted(std::uint32_t clientId, const std::map<std::uint64_t, Result>& results);
};

ReplicaView viewOf(const Replica& replica, std::uint32_t id, bool evil);

// All the rules
enum class Invariant
{
    Agreement, // Safety
    SameState, // Safety
    Validity, // Safety
    ExactlyOnce, // Safety
    CorrectAnswer, // Safety
    Progress // Liveness
};

bool isSafetyInvariant(Invariant invariant);

// Information about the violated invariant
struct Violation
{
    Invariant invariant = Invariant::Agreement;
    std::string detail; // a message
};

// The verdict of the checker about one Run
// Contains all the violations
struct Verdict
{
    std::vector<Violation> violations;

    [[nodiscard]] bool safe() const;
    [[nodiscard]] bool live() const;

    // The Verdict must be readable
    [[nodiscard]] std::string csv() const;
    static std::string csvHeader();   // "safety,liveness,failed"

    // Human readable report, one line per violation.
    [[nodiscard]] std::string report() const;
};

// The free functions of the checker

// One check per Invariant -> each returns its violations
std::vector<Violation> checkAgreement(const RunObservation& r);
std::vector<Violation> checkSameState(const RunObservation& r);
std::vector<Violation> checkValidity(const RunObservation& r);
std::vector<Violation> checkExactlyOnce(const RunObservation& r);
std::vector<Violation> checkCorrectAnswer(const RunObservation& r);
std::vector<Violation> checkProgress(const RunObservation& r);

// The function to check all invariant and give the verdict
Verdict check(const RunObservation& r);

#endif //ATTACK_LAB_BFT_CHECKER_H
