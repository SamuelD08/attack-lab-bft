//
// Created by sam on 07/11/2026.
//

#include "replica.h"

Replica::Replica(const std::uint32_t replicaId, Transport& network, const std::uint64_t maxFaulty, Signer& cryptoSigner): id(replicaId), transport(network), f(maxFaulty), n(3*f+1), signer(cryptoSigner)
{
}

void Replica::onMessage(const Message& m)
{
    // Check the request signature
    if (!signer.verify(m)) return;

    switch (m.type)
    {
    case MessageType::REQUEST:
        onMessageRequest(m);
        break;
    case MessageType::PRE_PREPARE:
        onMessagePrePrepare(m);
        break;
    case MessageType::PREPARE:
        onMessagePrepare(m);
        break;
    case MessageType::COMMIT:
        onMessageCommit(m);
        break;
    default:
        break;
    }

}

void Replica::onTimer(const std::uint64_t)
{
    // Nothing for the moment
}

void Replica::startRound(const Request& request)
{
    const std::uint64_t seq = nextSeq++;
    const Digest digest = requestDigest(request);

    // Fill RequestInformation
    RequestInformation& slot = requestInformation[seq];
    slot.digest = digest;
    slot.request = request;
    slot.preprepareAccepted = true;

    roundRunning = true;

    Message prePrepare;
    prePrepare.type = MessageType::PRE_PREPARE;
    prePrepare.sender = id;
    prePrepare.seq = seq;
    prePrepare.view = currentView;
    prePrepare.payload = request;
    prePrepare.digest = digest;

    // ATTACK FORGED_REQUEST
    if (evilMode == EvilMode::ForgedRequest)
    {
        prePrepare.payload.value = "hacked";
        prePrepare.payload.requestId = 999;
        prePrepare.digest = requestDigest(prePrepare.payload);
    }

    for (std::uint32_t replica = 0; replica < (n); replica++)
    {
        if (replica != id)
        {
            Message toSend = prePrepare;
            // ATTACK EQUIVOCATION -> the last gets another request (an old one to have a good signature)
            if (evilMode == EvilMode::Equivocation && replica == n-1 && previousRequest)
            {
                toSend.payload = *previousRequest;
                toSend.digest = requestDigest(toSend.payload);
            }

            // ATTACK EQUIVOCATION STUCK -> A to replica 1, B to replica 2 and 3
            if (evilMode == EvilMode::EquivocationStuck && (replica == n-1 || replica == n-2) && previousRequest)
            {
                toSend.payload = *previousRequest;
                toSend.digest = requestDigest(toSend.payload);
            }

            toSend.receiver = replica;
            signer.sign(toSend);
            transport.send(toSend);
        }
    }
    previousRequest = request;
}

void Replica::sendCommitIfPrepared(const std::uint64_t seq)
{
    auto it = requestInformation.find(seq);
    if (it == requestInformation.end()) return;
    RequestInformation& slot = it->second;
    if (!slot.preprepareAccepted || slot.commitSent) return;
    const auto voters = slot.whoVotePrepare.find(slot.digest);
    if (voters == slot.whoVotePrepare.end()) return;
    if (const std::size_t numVotes = voters->second.size(); numVotes < 2*f) return;

    // Create commit message
    slot.commitSent = true;
    Message commit;
    commit.digest = slot.digest;
    commit.sender = id;
    commit.seq = seq;
    commit.view = currentView;
    commit.type = MessageType::COMMIT;

    // Record my own commit
    slot.whoVoteCommit[slot.digest].insert(id);

    //Send it
    for (std::uint32_t replica = 0; replica < n; replica++)
    {
        if (replica == id) continue;
        commit.receiver = replica;
        signer.sign(commit);
        transport.send(commit);
    }
    // The replica can be the last one to commit
    executeReady();
}

void Replica::executeReady()
{
    while (true)
    {
        const std::uint64_t seq = lastExecuted + 1;

        auto slot = requestInformation.find(lastExecuted + 1);
        if (slot == requestInformation.end()) break;

        if (!isCommitted(seq)) break;

        Request r = slot->second.request;
        // Execute request
        //Check if it is already executed
        if (isNewer(lastRequestExecuted, r)){
            lastRequestExecuted[r.clientId] = r.requestId;
            const Result res = kv.execute(r);
            ledger[seq] = r;
            // Reply to the client
            Message m;
            m.receiver = r.clientId;
            m.seq = seq;
            m.result = res;
            m.type = MessageType::REPLY;
            m.sender = id;
            m.payload = r;
            m.view = currentView;

            // ATTACK WRONG-REPLY
            if (evilMode == EvilMode::WrongReply)
            {
                m.result.value = "evil";
            }

            signer.sign(m);
            transport.send(m);
        }
        lastExecuted = seq;

        // Primary only
        if (getPrimary() == id)
        {
            roundRunning = false;
            if (!waitingRequests.empty())
            {
                Request newRequest = waitingRequests.front();
                waitingRequests.pop();
                startRound(newRequest);

            }
        }
    }
}

void Replica::onMessageRequest(const Message& m)
{
    const Request& request = m.payload;
    // Check if the clientId is consistent with senderId
    if (request.clientId != m.sender) return;

    // Check clientSignature
    if (!signer.verifyRequest(m.payload)) return;

    // When a Request is receipt
    // Check that the replica is the primary
    if (getPrimary() != id)
    {
        return;
    }
    if (!isNewer(lastRequestId, request))
    {
        return;
    }
    lastRequestId[request.clientId] = request.requestId;

    // Check if there is no waiting request or we are not already in a round
    if (roundRunning || !waitingRequests.empty())
    {
        waitingRequests.push(request);
        return;
    }
    startRound(request);
}

void Replica::onMessagePrePrepare(const Message& m)
{
    if (!isInsideWindow(m.seq)) return;

    // Check if it is from the primary
    if (getPrimary() != m.sender) return;

    // Check the view
    if (currentView != m.view) return;

    // Check the digest
    if (m.digest != requestDigest(m.payload)) return;

    // Check the client signature
    if (!signer.verifyRequest(m.payload)) return;

    // Check that no other request was already accepted for this seq
    auto it = requestInformation.find(m.seq);
    if (it != requestInformation.end() && it->second.preprepareAccepted) return;

    // Record the slot
    RequestInformation& slot = requestInformation[m.seq];
    slot.request = m.payload;
    slot.digest = m.digest;
    slot.preprepareAccepted = true;
    // Record my own vote
    slot.whoVotePrepare[m.digest].insert(id);

    // Create a PREPARE message
    Message prepare;
    prepare.type = MessageType::PREPARE;
    prepare.sender = id;
    prepare.digest = slot.digest;
    prepare.view = currentView;
    prepare.seq = m.seq;

    // Send this message
    for (std::uint32_t replica = 0; replica < n; replica++)
    {
        if (replica == id) continue;
        prepare.receiver = replica;
        signer.sign(prepare);
        transport.send(prepare);

        // ATTACK FLOOD OF INVALID MESSAGE
        if (evilMode == EvilMode::FloodInvalidMessages)
        {
            Message flood = prepare;
            flood.signature.fill(0);
            for (int i = 0; i < 10; i++) transport.send(flood);
        }

    }
    sendCommitIfPrepared(prepare.seq);
}

void Replica::onMessagePrepare(const Message& m)
{
    if (!isInsideWindow(m.seq)) return;

    // Check that the sender is a replica and not a client
    if (m.sender >= n) return;

    // Check if it is not from the primary (the primary never send PREPARE)
    if (m.sender == getPrimary()) return;

    // Check the view
    if (currentView != m.view) return;

    // Record the sender in the votes
    RequestInformation& slot = requestInformation[m.seq];
    slot.whoVotePrepare[m.digest].insert(m.sender);

    sendCommitIfPrepared(m.seq);
}

void Replica::onMessageCommit(const Message& m)
{
    if (!isInsideWindow(m.seq)) return;

    // Check that the sender is a replica and not a client
    if (m.sender >= n) return;

    // Check the view
    if (currentView != m.view) return;

    // Record the sender in the votes
    RequestInformation& slot = requestInformation[m.seq];
    slot.whoVoteCommit[m.digest].insert(m.sender);

    executeReady();
}


std::uint32_t Replica::getPrimary() const
{
    return static_cast<std::uint32_t>(currentView % n);
}

const std::map<std::uint64_t, Request>& Replica::getLedger() const
{
    return ledger;
}

bool Replica::isNewer(const std::map<std::uint32_t, std::uint64_t>& last, const Request& request)
{
    const auto it = last.find(request.clientId); // find, not []: reading must not create entries
    const std::uint64_t lastId = (it == last.end()) ? 0 : it->second;
    return request.requestId > lastId;
}

bool Replica::isInsideWindow(const std::uint64_t seq) const
{
    return (seq > lastExecuted) && (seq <= lastExecuted + windowSize);
}

bool Replica::isCommitted(const std::uint64_t seq) const
{
    const auto it = requestInformation.find(seq);
    if (it == requestInformation.end()) return false;
    const auto& slot = it->second;
    if (!slot.preprepareAccepted) return false;
    const auto prepares = slot.whoVotePrepare.find(slot.digest);
    if (prepares == slot.whoVotePrepare.end() || prepares->second.size() < 2*f) return false;
    const auto voters = slot.whoVoteCommit.find(slot.digest);
    if (voters == slot.whoVoteCommit.end()) return false;
    return voters->second.size() >= 2*f+1;
}

const KVStore& Replica::getKVStore() const
{
    return kv;
}

std::uint64_t Replica::getLastExecuted() const
{
    return lastExecuted;
}

void Replica::setEvilMode(EvilMode mode)
{
    evilMode = mode;
}
