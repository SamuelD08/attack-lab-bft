//
// Created by sam on 04/12/2026.
//

#include "sodiumSigner.h"

#include <stdexcept>

void SodiumSigner::sign(Message& m)
{
    const std::vector<unsigned char> bytes = bytesToSign(m);
    crypto_sign_detached(m.signature.data(), nullptr, bytes.data(), bytes.size(), secretKey);
}

bool SodiumSigner::verify(const Message& m)
{
    const auto it = directory.find(m.sender);
    if (it == directory.end()) return false;

    const std::vector<unsigned char> bytes = bytesToSign(m);
    return (crypto_sign_verify_detached(m.signature.data(), bytes.data(), bytes.size(), it->second) == 0);
}

SodiumSigner::SodiumSigner(const std::uint32_t id, KeyDirectory& keys) : directory(keys)
{
    if (sodium_init() < 0) throw std::runtime_error("libsodium could not start");

    crypto_sign_keypair(keys[id] /*Will create an entry*/, secretKey);
}

void SodiumSigner::signRequest(Request& r)
{
    const std::vector<unsigned char> bytes = bytesOfRequest(r);
    crypto_sign_detached(r.clientSignature.data(), nullptr, bytes.data(), bytes.size(), secretKey);
}

bool SodiumSigner::verifyRequest(const Request& r)
{
    const auto it = directory.find(r.clientId);
    if (it == directory.end()) return false;

    const std::vector<unsigned char> bytes = bytesOfRequest(r);
    return (crypto_sign_verify_detached(r.clientSignature.data(), bytes.data(), bytes.size(), it->second) == 0);
}
