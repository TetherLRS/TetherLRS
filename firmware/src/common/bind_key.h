//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// The key the two ends agree on at bind
//*******************************************************
// Each end draws a secret and sends the public half of it (X25519). From the other's half both work out the same key,
// which nobody who records the bind can, and with it the Tx seals the key of its link: several receivers get the same.
// Someone who talks during the bind, with power enough to reach both, could still pose as the other end. Where that
// matters there is the link key, which never goes over the air.
#ifndef BIND_KEY_H
#define BIND_KEY_H
#pragma once


#include <inttypes.h>
#include <string.h>
#include "crypto.h"
#include "thirdparty/monocypher/src/monocypher.h"


#define BIND_KEY_FIELD_LEN  32 // in the bind frames: a public half, or the link's key sealed

typedef enum {
    BIND_KEY_NONE = 0, // this Tx cannot encrypt
    BIND_KEY_PUBLIC,
    BIND_KEY_SEALED,
} BIND_KEY_ENUM;


class tBindKey
{
  public:
    void Forget(void) { agreed = false; }

    void Start(const uint8_t random[32])
    {
        memcpy(secret, random, 32);
        crypto_x25519_public_key(own, secret);
        agreed = false;
    }

    const uint8_t* Public(void) const { return own; }

    // the other's half came; it takes a while the first time, up to some 0.1 s. False: it is none
    bool Peer(const uint8_t theirs[32], bool is_tx)
    {
        if (agreed && !memcmp(peer, theirs, 32)) return true;
        uint8_t source[3 * 32];
        crypto_x25519(source, secret, theirs);
        uint8_t any = 0;
        for (uint8_t i = 0; i < 32; i++) any |= source[i];
        if (!any) return false;
        memcpy(source + 32, (is_tx) ? own : theirs, 32);
        memcpy(source + 64, (is_tx) ? theirs : own, 32);
        uint8_t key[32];
        uint8_t nonce[12] = {};
        crypto_blake2b(key, 32, source, sizeof(source));
        crypto_chacha20_ietf(stream, nullptr, sizeof(stream), key, nonce, 0);
        memcpy(peer, theirs, 32);
        agreed = true;
        return true;
    }

    bool Agreed(void) const { return agreed; }

    // one key goes that way in a bind, again and again
    void Seal(uint8_t field[BIND_KEY_FIELD_LEN], const uint8_t bind_key[CRYPTO_BIND_KEY_LEN]) const
    {
        for (uint8_t i = 0; i < CRYPTO_BIND_KEY_LEN; i++) field[i] = bind_key[i] ^ stream[32 + i];
        crypto_poly1305(field + CRYPTO_BIND_KEY_LEN, field, CRYPTO_BIND_KEY_LEN, stream);
    }

    bool Open(uint8_t bind_key[CRYPTO_BIND_KEY_LEN], const uint8_t field[BIND_KEY_FIELD_LEN]) const
    {
        uint8_t mac[16];
        if (!agreed) return false;
        crypto_poly1305(mac, field, CRYPTO_BIND_KEY_LEN, stream);
        if (memcmp(mac, field + CRYPTO_BIND_KEY_LEN, 16)) return false;
        for (uint8_t i = 0; i < CRYPTO_BIND_KEY_LEN; i++) bind_key[i] = field[i] ^ stream[32 + i];
        return true;
    }

  private:
    uint8_t secret[32];
    uint8_t own[32]; // public
    uint8_t peer[32];
    uint8_t stream[32 + CRYPTO_BIND_KEY_LEN]; // the MAC's key and what hides the link's
    bool agreed;
};


#endif // BIND_KEY_H
