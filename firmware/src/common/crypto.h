//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// CRYPTO
//*******************************************************
// Based on Monocypher, https://github.com/LoupVaillant/monocypher
/*
Key handling:
- the static key comes from the bind phrase and the link key when one is set, else from the bind phrase, the Tx uid
  and the 8-byte random the Tx sent at bind. Without a link key that material went over the air in plain text at
  bind, so bind in a safe place and bind again if in doubt. With a link key no air bind is needed: radios flashed
  with the same phrase and key share the static key.
- the keys of a session: the Tx draws a random at start for the frames it sends (one key for every receiver of
  the group) and a random for each receiver that asks for a key, for the frames that receiver sends. Both go to
  the receiver in GET_RX_SETUPDATA_STARTUP, encrypted and authenticated with the static key (12-byte random nonce,
  8-byte MAC). They last through a loss of the link: only a receiver that has lost them asks again.
- the receiver takes new keys only from a STARTUP that names the random it asked with last (RX_HELLO), and draws
  another one then: a STARTUP recorded earlier is worth nothing, so an old key never comes back and no nonce is ever
  used twice under one key. A Tx that hears nobody (Downlink off) cannot know that random: its STARTUP says so, and a
  receiver takes it only while it has no link.
- every frame has a nonce of its own, also when its data goes out again, and with a MAC a nonce that is not above the
  last one is refused: a recorded frame is worth nothing either. A STARTUP tells the count the Tx is at, for the
  receiver that comes back under a key the Tx used all along.
- a frame is sealed as in NaCl's secretbox: the first 32 bytes of the key stream are the MAC's key, the data takes
  the ones after them. The MAC covers the header, the nonce and the encrypted data.
- privacy levels
    off: nothing
    level 1: only encryption                       (3 bytes nonce, no authentication, old frames are not refused)
    level 2: encryption + authentication           (3 bytes nonce, 3 bytes mac)
    level 3: stronger encryption + authentication  (4 bytes nonce, 8 bytes mac)
*/
//*******************************************************
#ifndef CRYPTO_H
#define CRYPTO_H
#pragma once


#include <inttypes.h>


#define CRYPTO_STARTUP_LEN    48 // three 8-byte randoms, the 4-byte count, the 12-byte nonce and the 8-byte mac
#define CRYPTO_HELLO_ONE_WAY  UINT64_MAX // in the place of the receiver's random: the Tx cannot hear it
#define CRYPTO_NONCE_MAX_LEN  12 // maximum length of nonce and mac
#define CRYPTO_SLOT_NUM  4 // receivers a Tx holds a receive key for; the same on both roles, this header is one TU's view

typedef enum {
    CRYPTO_STARTUP_REFUSED = 0, // its MAC did not hold: not from the Tx, or for another slot
    CRYPTO_STARTUP_ASK, // it does not name this receiver's random: an old one, or the Tx does not know it yet
    CRYPTO_STARTUP_SAME, // the keys held already, the counters go on
    CRYPTO_STARTUP_NEW_KEYS,
} CRYPTO_STARTUP_ENUM;


class tCrypto
{
  public:
    typedef enum {
        TX = 0,
        RX,
    } ROLE_ENUM;

    void Init(
        uint8_t role,
        char* const bind_phrase, uint8_t tx_uid[12], uint64_t tx_random,
        uint8_t privacy_level, const uint8_t* const link_key);

    void Restart(void); // the session's secrets go, the static ones stay: the link starts again
    void SetTransmitKey(uint64_t random); // the key of the frames this side sends
    void SetReceiveKey(uint8_t slot, uint64_t random); // the key of the frames received from that slot, the Rx uses slot 0
    void SealStartup(uint8_t* const buf48, uint8_t slot, uint64_t hello, uint64_t startup_random, uint64_t bind_random); // Tx only
    uint8_t OpenStartup(uint8_t* const buf48, uint8_t slot, bool linked); // Rx only, CRYPTO_STARTUP_ENUM
    uint64_t Hello(const uint32_t noise[4]); // Rx only: the random its next STARTUP has to name; noise for a new one

    bool ValidKeys(uint8_t slot = 0);
    bool SessionKeys(void) { return !_privacy_level || (_key_tx_set && _key_rx_set[0]); } // Rx: both, from a STARTUP

    uint8_t PrivacyLevel(void) { return _privacy_level; }
    uint16_t NonceLen(void);
    bool NonceRunsOut(void); // a 3 byte nonce nears its wrap under this transmit key, which has to change

    // buf: the header the MAC covers, the room for MAC and nonce (NonceLen()), the data; all in place
    // lane: which of two bonded radios, a frame of one is refused as the other's
    void Seal(uint8_t lane, uint8_t* const buf, uint8_t header_len, uint8_t data_len);
    bool Open(uint8_t slot, uint8_t lane, uint8_t* const buf, uint8_t header_len, uint8_t data_len);

    uint64_t SessionRandom(void) { return (_key_rx_set[0]) ? _receive_random[0] : 0; } // Rx only, only for reporting, no function

    uint32_t mac_errors;
    uint32_t replay_counts;

  private:
    uint8_t _role;
    uint8_t _privacy_level;

    uint8_t _nonce_len;
    uint8_t _mac_len;

    bool _static_valid;
    uint8_t _static_source[80]; // 78 used
    uint8_t _static_key[32];

    uint32_t _startup_nonce_u32;

    uint64_t _transmit_random;
    uint8_t _key_tx[32];
    bool _key_tx_set;
    uint32_t _nonce_u32;

    uint64_t _hello;
    uint32_t _hello_count;

    uint64_t _receive_random[CRYPTO_SLOT_NUM];
    uint8_t _key_rx[CRYPTO_SLOT_NUM][32];
    bool _key_rx_set[CRYPTO_SLOT_NUM];
    uint32_t _nonce_u32_last_received[CRYPTO_SLOT_NUM];

    void _derive_key(uint8_t key[32], uint64_t random);

    void _nonce_set(uint8_t nonce[12], const uint8_t* const nonce_sent, bool from_rx, uint8_t lane);
    void _key_stream(uint8_t block0[64], const uint8_t key[32], uint8_t nonce[12], uint8_t* const data, uint8_t len);
    void _mac(uint8_t mac[16], const uint8_t block0[64], const uint8_t* const buf, uint8_t header_len, uint8_t data_len);
};


#endif // CRYPTO_H
