//
// Created by sam on 04/12/2026.
//
//
// Unit tests for the invariant checker.
//
//
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>

#include "check/checker.h"
#include "kv/kv_store.h"

namespace
{
    constexpr std::uint32_t kClient = 100;

    using Ledger = std::map<std::uint64_t, Request>; // seq -> request

    Request put(std::uint64_t requestId, const std::string& key, const std::string& value)
    {
        Request r;
        r.clientId = kClient;
        r.requestId = requestId;
        r.op = Operation::Put;
        r.key = key;
        r.value = value;
        return r;
    }

    Request get(std::uint64_t requestId, const std::string& key)
    {
        Request r;
        r.clientId = kClient;
        r.requestId = requestId;
        r.op = Operation::Get;
        r.key = key;
        return r;
    }

    // put x=1, put y=2, get x (the get checks that answers depend on the state)
    Ledger normalLedger()
    {
        return {{1, put(1, "x", "1")}, {2, put(2, "y", "2")}, {3, get(3, "x")}};
    }

    // The store digest of a replica that executed `ledger` in order.
    auto digestAfter(const Ledger& ledger)
    {
        KVStore store;
        for (const auto& [seq, request] : ledger) store.execute(request);
        return store.digest();
    }

    ReplicaView replica(std::uint32_t id, const Ledger& ledger, bool evil = false)
    {
        ReplicaView v;
        v.id = id;
        v.evil = evil;
        v.lastExecuted = ledger.empty() ? 0 : ledger.rbegin()->first;
        v.ledger = ledger;
        v.stateDigest = digestAfter(ledger);
        return v;
    }

    // The answers the client gets when `ledger` is executed on a fresh store.
    std::map<std::uint64_t, Result> answersFor(const Ledger& ledger)
    {
        KVStore store;
        std::map<std::uint64_t, Result> answers;
        for (const auto& [seq, request] : ledger)
        {
            answers.insert_or_assign(request.requestId, store.execute(request));
        }
        return answers;
    }

    // Everything went well: 4 correct replicas with the same ledger,
    // every request was issued by the client and every answer accepted.
    RunObservation honestRun(const Ledger& ledger = normalLedger())
    {
        RunObservation run;
        for (const auto& [seq, request] : ledger) run.addIssued(request);
        for (std::uint32_t id = 0; id < 4; id++) run.replicas.push_back(replica(id, ledger));
        run.addAccepted(kClient, answersFor(ledger));
        return run;
    }
}

// ---------- the honest case ----------

TEST(Checker, HonestRunIsSafeAndLive)
{
    const Verdict v = check(honestRun());
    EXPECT_TRUE(v.safe());
    EXPECT_TRUE(v.live());
    EXPECT_TRUE(v.violations.empty()) << v.report();
    EXPECT_EQ(v.csv(), "SAFE,LIVE,none");
}

TEST(Checker, EmptyRunIsSafeAndLive)
{
    // No replica, no request: nothing can be wrong (and nothing must crash).
    EXPECT_EQ(check(RunObservation{}).csv(), "SAFE,LIVE,none");
}

// ---------- Agreement ----------

TEST(Checker, TwoCorrectReplicasDecidingDifferentRequestsBreakAgreement)
{
    RunObservation run = honestRun();
    Ledger other = normalLedger();
    other.at(2) = put(2, "y", "222"); // same ids, other content, at seq 2
    run.replicas[1] = replica(1, other);

    // replica 1 disagrees with 0, 2 and 3: one violation per pair
    EXPECT_EQ(checkAgreement(run).size(), 3);
    EXPECT_FALSE(check(run).safe());
}

TEST(Checker, AnEvilReplicaIsIgnored)
{
    RunObservation run = honestRun();
    Ledger other = normalLedger();
    other.at(2) = put(2, "y", "222");
    other[4] = put(99, "z", "evil"); // even a request nobody sent
    run.replicas[1] = replica(1, other, true);

    // the evil replica may store anything: the checker only judges correct replicas
    const Verdict v = check(run);
    EXPECT_TRUE(v.violations.empty()) << v.report();
    EXPECT_EQ(v.csv(), "SAFE,LIVE,none");
}

TEST(Checker, AReplicaThatIsBehindIsNotADisagreement)
{
    RunObservation run = honestRun();
    run.replicas[3] = replica(3, {{1, put(1, "x", "1")}}); // executed seq 1 only

    // slow is not unsafe: only slots that both replicas decided are compared
    EXPECT_TRUE(checkAgreement(run).empty());
    EXPECT_TRUE(checkSameState(run).empty());
    EXPECT_EQ(check(run).csv(), "SAFE,LIVE,none");
}

TEST(Checker, ASlotSkippedByAllReplicasIsFine)
{
    // seq 2 was a duplicate that every replica skipped: no request there
    const Ledger gap = {{1, put(1, "x", "1")}, {3, get(3, "x")}};
    EXPECT_EQ(check(honestRun(gap)).csv(), "SAFE,LIVE,none");
}

TEST(Checker, ASlotSkippedByOneReplicaOnlyIsADisagreement)
{
    RunObservation run = honestRun();
    run.replicas[1] = replica(1, {{1, put(1, "x", "1")}, {3, get(3, "x")}}); // nothing at seq 2

    EXPECT_EQ(checkAgreement(run).size(), 3);
}

// ---------- SameState ----------

TEST(Checker, SameProgressButDifferentStoreBreaksSameState)
{
    RunObservation run = honestRun();
    run.replicas[3].stateDigest = digestAfter({{1, put(1, "x", "something else")}});

    // replica 3 differs from 0, 1 and 2, all at seq 3
    EXPECT_EQ(checkSameState(run).size(), 3);
    EXPECT_FALSE(check(run).safe());
}

// ---------- Validity ----------

TEST(Checker, ExecutingARequestNoClientSentBreaksValidity)
{
    // a forged request that gets executed by every correct replica
    RunObservation run = honestRun();
    for (ReplicaView& r : run.replicas)
    {
        Ledger ledger = r.ledger;
        ledger[4] = put(99, "z", "forged");
        r = replica(r.id, ledger);
    }

    EXPECT_EQ(checkValidity(run).size(), 4); // one per correct replica
    EXPECT_EQ(check(run).csv(), "UNSAFE,LIVE,Validity");
}

TEST(Checker, ExecutingAModifiedRequestBreaksValidity)
{
    // the client sent put x=1, the replicas executed put x=999 (same ids)
    RunObservation run = honestRun();
    Ledger tampered = normalLedger();
    tampered.at(1).value = "999";
    for (ReplicaView& r : run.replicas) r = replica(r.id, tampered);

    EXPECT_EQ(checkValidity(run).size(), 4);
    EXPECT_FALSE(check(run).safe());
}

// ---------- ExactlyOnce ----------

TEST(Checker, ExecutingTheSameRequestTwiceBreaksExactlyOnce)
{
    RunObservation run = honestRun();
    Ledger twice = normalLedger();
    twice[4] = put(1, "x", "1"); // request 1 again, at seq 4
    run.replicas[0] = replica(0, twice);

    EXPECT_EQ(checkExactlyOnce(run).size(), 1);
    EXPECT_FALSE(check(run).safe());
}

// ---------- CorrectAnswer ----------

TEST(Checker, AcceptingAWrongValueBreaksCorrectAnswer)
{
    RunObservation run = honestRun();
    run.accepted.at({kClient, 3}).value = "999"; // "get x" should answer 1

    EXPECT_EQ(checkCorrectAnswer(run).size(), 1u);
    EXPECT_EQ(check(run).csv(), "UNSAFE,LIVE,CorrectAnswer");
}

TEST(Checker, AcceptingAnAnswerNoCorrectReplicaComputedBreaksCorrectAnswer)
{
    RunObservation run = honestRun();
    run.accepted.insert_or_assign(RequestKey{kClient, 50}, run.accepted.at({kClient, 1}));

    EXPECT_EQ(checkCorrectAnswer(run).size(), 1);
}

// ----------- Progress (liveness) -------------

TEST(Checker, ARequestNeverAcceptedBreaksProgressButNotSafety)
{
    RunObservation run = honestRun();
    run.accepted.erase({kClient, 3});

    EXPECT_EQ(checkProgress(run).size(), 1);
    const Verdict v = check(run);
    EXPECT_TRUE(v.safe());
    EXPECT_FALSE(v.live());
    EXPECT_EQ(v.csv(), "SAFE,STUCK,Progress");
}

// ---------- Verdict output ---------

TEST(Checker, OnlyProgressIsALivenessInvariant)
{
    EXPECT_FALSE(isSafetyInvariant(Invariant::Progress));
    for (Invariant i : {Invariant::Agreement, Invariant::SameState, Invariant::Validity,
                        Invariant::ExactlyOnce, Invariant::CorrectAnswer})
    {
        EXPECT_TRUE(isSafetyInvariant(i));
    }
}

TEST(Checker, CsvNamesEachFailedInvariantOnceAndInOrder)
{
    RunObservation run = honestRun();
    run.accepted.at({kClient, 3}).value = "999"; // CorrectAnswer
    run.accepted.erase({kClient, 2});            // Progress
    run.replicas[3].stateDigest = digestAfter({}); // SameState, 3 violations

    EXPECT_EQ(check(run).csv(), "UNSAFE,STUCK,SameState|CorrectAnswer|Progress");
}

TEST(Checker, ReportHasAHeaderAndOneLinePerViolation)
{
    RunObservation run = honestRun();
    run.accepted.erase({kClient, 3});
    const std::string report = check(run).report();

    EXPECT_EQ(report.rfind("SAFE STUCK\n", 0), 0); // starts with the header
    EXPECT_NE(report.find("  Progress: "), std::string::npos);
}