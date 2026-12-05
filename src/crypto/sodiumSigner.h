//
// Created by sam on 04/12/2026.
//

#ifndef ATTACK_LAB_BFT_SODIUMSIGNER_H
#define ATTACK_LAB_BFT_SODIUMSIGNER_H
#include "signer.h"
#include <sodium.h>
#include <map>
#include <cstdint>

using PublicKey = unsigned char[crypto_sign_PUBLICKEYBYTES];
using PrivateKey = unsigned char[crypto_sign_SECRETKEYBYTES];
using KeyDirectory = std::map<std::uint32_t, PublicKey>;

class SodiumSigner: public Signer
{
private:
    PrivateKey secretKey{};
    KeyDirectory& directory; // shared by all signers

public:
    SodiumSigner(std::uint32_t id, KeyDirectory& keys);

    void sign(Message& m) override;
    bool verify(const Message& m) override;

    void signRequest(Request& r) override;
    bool verifyRequest(const Request& r) override;
};


#endif //ATTACK_LAB_BFT_SODIUMSIGNER_H
