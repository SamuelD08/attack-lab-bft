//
// Created by sam on 04/12/2026.
//
// Tests for the SodiumSigner.
//
#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "crypto/sodiumSigner.h"
#include "protocol/message.h"

namespace
{
    // A client request as the primary would forward it, claiming to come from `sender`.
    Message messageFrom(std::uint32_t sender)
    {
        Message m;
        m.sender = sender;
        m.receiver = 1;
        m.type = MessageType::PRE_PREPARE;
        m.view = 0;
        m.seq = 5;
        m.payload.clientId = 100;
        m.payload.requestId = 7;
        m.payload.op = Operation::Put;
        m.payload.key = "x";
        m.payload.value = "1";
        m.result.value = "ok";
        return m;
    }

    // The four replicas (0..3) and the client (100), sharing one key directory.
    struct Nodes
    {
        KeyDirectory keys; // FIRST: it must live longer than the signers
        SodiumSigner r0{0, keys}, r1{1, keys}, r2{2, keys}, r3{3, keys}, client{100, keys};
    };
}

// ---------- keys ----------

TEST(SodiumSigner, EveryNodePutsItsOwnPublicKeyInTheDirectory)
{
    Nodes nodes;
    ASSERT_EQ(nodes.keys.size(), 5);
    for (std::uint32_t id : {0, 1, 2, 3, 100})
    {
        EXPECT_TRUE(nodes.keys.contains(id)) << "no key for node " << id;
    }
}

// ---------- good signatures are accepted ----------

TEST(SodiumSigner, AcceptsAMessageSignedByItsSender)
{
    Nodes nodes;
    Message m = messageFrom(0);
    nodes.r0.sign(m);

    EXPECT_TRUE(nodes.r1.verify(m));
}

TEST(SodiumSigner, EveryNodeCanCheckEveryOtherNode)
{
    Nodes nodes;
    const std::vector<std::pair<std::uint32_t, SodiumSigner*>> all = {
        {0, &nodes.r0}, {1, &nodes.r1}, {2, &nodes.r2}, {3, &nodes.r3}, {100, &nodes.client}};

    for (const auto& [senderId, sender] : all)
    {
        Message m = messageFrom(senderId);
        sender->sign(m);
        for (const auto& [checkerId, checker] : all)
        {
            EXPECT_TRUE(checker->verify(m)) << "node " << checkerId << " rejected node " << senderId;
        }
    }
}

TEST(SodiumSigner, SigningAgainAfterAChangeIsAccepted)
{
    // a replica may fill a field, then sign again: only the last signature counts
    Nodes nodes;
    Message m = messageFrom(0);
    nodes.r0.sign(m);
    m.result.value = "changed";
    nodes.r0.sign(m);

    EXPECT_TRUE(nodes.r1.verify(m));
}

TEST(SodiumSigner, WorksThroughTheSignerInterface)
{
    // the protocol only sees Signer&
    Nodes nodes;
    Signer& signer0 = nodes.r0;
    Signer& signer1 = nodes.r1;

    Message m = messageFrom(0);
    signer0.sign(m);

    EXPECT_TRUE(signer1.verify(m));
}

// ---------- anything changed after signing is rejected ----------

TEST(SodiumSigner, RejectsAMessageChangedAfterSigning)
{
    // each change touches ONE field covered by bytesToSign()
    const std::vector<std::pair<std::string, std::function<void(Message&)>>> changes = {
        {"receiver", [](Message& m) { m.receiver = 2; }},
        {"type", [](Message& m) { m.type = MessageType::COMMIT; }},
        {"view", [](Message& m) { m.view = 1; }},
        {"seq", [](Message& m) { m.seq = 6; }},
        {"digest", [](Message& m) { m.digest[0] ^= 1; }},
        {"client id", [](Message& m) { m.payload.clientId = 101; }},
        {"request id", [](Message& m) { m.payload.requestId = 8; }},
        {"operation", [](Message& m) { m.payload.op = Operation::Get; }},
        {"key", [](Message& m) { m.payload.key = "y"; }},
        {"value", [](Message& m) { m.payload.value = "2"; }},
        {"result status", [](Message& m) { m.result.status = static_cast<decltype(m.result.status)>(static_cast<int>(m.result.status) + 1); }},
        {"result value", [](Message& m) { m.result.value = "not ok"; }},
    };

    Nodes nodes;
    for (const auto& [field, change] : changes)
    {
        Message m = messageFrom(0);
        nodes.r0.sign(m);
        change(m);
        EXPECT_FALSE(nodes.r1.verify(m)) << "a change of the " << field << " was not detected";
    }
}

TEST(SodiumSigner, RejectsAChangedSignature)
{
    Nodes nodes;
    Message m = messageFrom(0);
    nodes.r0.sign(m);
    m.signature[0] ^= 1; // one bit

    EXPECT_FALSE(nodes.r1.verify(m));
}

TEST(SodiumSigner, RejectsAnUnsignedMessage)
{
    Nodes nodes;
    const Message m = messageFrom(0); // signature is all zeros

    EXPECT_FALSE(nodes.r1.verify(m));
}

// ---------- lying about the sender ----------

TEST(SodiumSigner, RejectsAChangedSender)
{
    Nodes nodes;
    Message m = messageFrom(0);
    nodes.r0.sign(m);
    m.sender = 2; // someone changes the sender after signing

    EXPECT_FALSE(nodes.r1.verify(m));
}

TEST(SodiumSigner, RejectsAMessageSignedByAnotherNode)
{
    // an evil replica 2 pretends to be replica 0 but can only sign with its own key
    Nodes nodes;
    Message m = messageFrom(0);
    nodes.r2.sign(m);

    EXPECT_FALSE(nodes.r1.verify(m));
}

TEST(SodiumSigner, RejectsARequestForgedByAReplica)
{
    // the forged-request attack: a replica signs a request in the client's name
    Nodes nodes;
    Message m = messageFrom(100);
    m.type = MessageType::REQUEST;
    nodes.r0.sign(m);

    EXPECT_FALSE(nodes.r1.verify(m));
}

TEST(SodiumSigner, RejectsAnUnknownSenderWithoutCrashing)
{
    Nodes nodes;
    Message m = messageFrom(77); // node 77 does not exist
    nodes.r0.sign(m);

    EXPECT_FALSE(nodes.r1.verify(m));
}

TEST(SodiumSigner, DoesNotTrustAKeyFromAnotherDirectory)
{
    // node 0 of ANOTHER system has the same id, but not the same key
    Nodes nodes;
    Nodes otherSystem;
    Message m = messageFrom(0);
    otherSystem.r0.sign(m);

    EXPECT_FALSE(nodes.r1.verify(m));
}