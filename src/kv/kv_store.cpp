//
// Created by sam on 03/11/2026.
//

#include "kv_store.h"


//Helpers
namespace
{
    void appendU64(std::vector<unsigned char>& out, std::uint64_t value)
    {
        const auto* p = reinterpret_cast<const unsigned char*>(&value);
        out.insert(out.end(), p, p + sizeof(value));
    }
    void appendU32(std::vector<unsigned char>& out, std::uint32_t value)
    {
        const auto* p = reinterpret_cast<const unsigned char*>(&value);
        out.insert(out.end(), p, p + sizeof(value));
    }
    void appendU8(std::vector<unsigned char>& out, std::uint8_t value)
    {
        const auto* p = reinterpret_cast<const unsigned char*>(&value);
        out.insert(out.end(), p, p + sizeof(value));
    }
    void appendBytes(std::vector<unsigned char>& out, const std::string& s)
    {
        appendU64(out, s.size());
        for (auto element : s)
        {
            out.insert(out.end(), &element, &element + sizeof(element));
        }
    }

    void appendRequest(std::vector<unsigned char>& out, const Request& request)
    {
        appendU32(out, request.clientId);
        appendU64(out, request.requestId);
        appendU8(out, static_cast<std::uint8_t>(request.op));
        appendBytes(out, request.key);
        appendBytes(out, request.value);
    }
}

Result KVStore::execute(const Request& req)
{
    Result res;
    if (req.key.empty())
    {
        res.status = Status::InvalidKey;
        return res;
    }
    switch (req.op)
    {
    case Operation::Put:
        data[req.key] = req.value;
        res.status = Status::Ok;
        res.value = req.value;
        break;
    case Operation::Get:
    {
        auto it = data.find(req.key);
        if (it != data.end())
        {
            res.value = it->second;
            res.status = Status::Ok;
        } else
        {
            res.status = Status::NotFound;
        }
        break;
    }
    }
    return res;
}

Digest KVStore::digest() const
{
    Digest d;
    crypto_hash_sha256_state state;
    crypto_hash_sha256_init(&state);
    for (const auto& [key, value] : data)
    {
        // For each (key, value) in key order: len(key) as 8 bytes | key | len(value) as 8 bytes | value
        const std::uint64_t kLength = key.length();
        const std::uint64_t vLength = value.length();
        crypto_hash_sha256_update(&state, reinterpret_cast<const unsigned char*>(&kLength), sizeof(kLength));
        crypto_hash_sha256_update(&state, reinterpret_cast<const unsigned char*>(key.data()), kLength);
        crypto_hash_sha256_update(&state, reinterpret_cast<const unsigned char*>(&vLength), sizeof(vLength));
        crypto_hash_sha256_update(&state, reinterpret_cast<const unsigned char*>(value.data()), vLength);
    }
    crypto_hash_sha256_final(&state, d.data());
    return d;
}

std::vector<unsigned char> bytesOfRequest(const Request& r)
{
    std::vector<unsigned char> request_serialized;
    appendRequest(request_serialized, r);
    return request_serialized;
}


bool Request::operator==(const Request& r) const
{
    return clientId == r.clientId && requestId == r.requestId && op == r.op
       && key == r.key && value == r.value;
}
