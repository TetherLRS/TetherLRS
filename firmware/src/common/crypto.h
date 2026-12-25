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
- the static key comes from the bind phrase, the key the two ends agreed on at bind and the link key when one is set.
  With a link key no air bind is needed: radios flashed with the same phrase and key share the static key.
- the hop key comes from the static key: it picks the channels and their order, see fhss.h.
- the keys of a session: the Tx draws a random at start for the frames it sends (one key for every receiver of
  the group) and a random for each receiver that asks for a key, for the frames that receiver sends. Both go to
  the receiver in GET_RX_SETUPDATA_STARTUP, encrypted with the static key (12-byte random nonce). They last through a
  loss of the link: only a receiver that has lost them asks again.
- the receiver takes new keys only from a STARTUP that names the random it asked with last (RX_HELLO), and draws
  another one then: a STARTUP recorded earlier is worth nothing, so an old key never comes back and no nonce is ever
  used twice under one key.
- the STARTUP and the HELLO, header and all, have a MAC of the static key, good for the cycle they are sent in.
- a Tx that hears nobody (Downlink off) cannot know the receiver's random. Its sessions have a number in the place of
  it, one more each time, which it stores, and the receiver the last one it took: an older one is refused. No key for
  the receiver's own frames comes that way.
- the nonce of a frame is when its cycle began on the link's clock, which both ends know: it costs no bytes. The clock
  starts anywhere, and a STARTUP tells it. No end seals two frames of one lane in the same cycle, or in one before the
  last, and none opens them: a recorded frame is worth nothing either.
- since the nonce is known beforehand, the key stream is made while the radio sends or listens, see Ahead(): when the
  frame comes only the MAC is left.
- a frame is sealed as in NaCl's secretbox: the first 32 bytes of the key stream are the MAC's key, the data takes
  the ones after them. The MAC covers the header and the encrypted data.
- privacy levels
    off
    signed: only authentication, for bands where encryption is not allowed (8 bytes mac)
    light:  encryption + authentication (4 bytes mac)
    strong: encryption + authentication (8 bytes mac)
    max:    encryption + authentication (16 bytes mac, all of Poly1305's)
*/
//*******************************************************
#ifndef CRYPTO_H
#define CRYPTO_H
#pragma once


#include <inttypes.h>
#include <string.h>


#define CRYPTO_BIND_KEY_LEN   16
#define CRYPTO_STARTUP_LEN    40 // three 8-byte randoms, the 4-byte time and the 12-byte nonce
#define CRYPTO_HELLO_LEN      8
#define CRYPTO_PLAIN_MAC_LEN  8 // of the STARTUP and the HELLO, at the end of their data
#define CRYPTO_MAC_MAX_LEN    16
#define CRYPTO_AHEAD_BLOCKS   3 // of 64 bytes: the MAC's 32, and up to 160 of data
#define CRYPTO_SLOT_NUM  4 // receivers a Tx holds a receive key for; the same on both roles, this header is one TU's view

typedef enum {
    CRYPTO_STARTUP_REFUSED = 0, // it was recorded: not from the Tx
    CRYPTO_STARTUP_ASK, // it does not name this receiver's random: an old one, or the Tx does not know it yet
    CRYPTO_STARTUP_OTHERS, // another receiver's, from the Tx whose keys this one has
    CRYPTO_STARTUP_SAME, // the keys held already
    CRYPTO_STARTUP_NEW_KEYS,
} CRYPTO_STARTUP_ENUM;


bool crypto_key_there(const uint8_t* const key, uint8_t len); // not all zero and 0xFF

// tells the two ends whether they hold the same key, and nobody which one. 0: there is none, and with a privacy level no link
uint8_t crypto_key_tag(const uint8_t bind_key[CRYPTO_BIND_KEY_LEN], const uint8_t link_key[32]);


class tCrypto
{
  public:
    typedef enum {
        TX = 0,
        RX,
    } ROLE_ENUM;

    struct tAhead
    {
        uint32_t cycle;
        uint8_t blocks; // done
        uint8_t stream[64 * CRYPTO_AHEAD_BLOCKS];
    };

    // before anything else: the memory for what is made ahead, of so many lanes this end sends, and of so many lanes or
    // receivers it hears
    void Store(tAhead* const store, uint8_t tx, uint8_t rx) { _ahead_tx = store; _ahead_rx = store + tx; _ahead_tx_num = tx; _ahead_rx_num = rx; }

    // bind_key, link_key: crypto_key_there() tells whether there is one
    void Init(uint8_t role, const char* const bind_phrase, const uint8_t bind_key[CRYPTO_BIND_KEY_LEN], const uint8_t link_key[32],
              uint8_t privacy_level);

    void Restart(void); // the session's secrets go, the static ones stay: the link starts again
    void SetTransmitKey(uint64_t random); // the key of the frames this side sends
    void SetReceiveKey(uint8_t slot, uint64_t random); // the key of the frames received from that slot, the Rx uses slot 0
    void SealStartup(uint8_t* const buf40, uint8_t slot, uint64_t hello, uint32_t cycle, uint64_t startup_random); // Tx only
    // Rx only, CRYPTO_STARTUP_ENUM, once its MAC held; mine: it is for this receiver
    uint8_t OpenStartup(uint8_t* const buf40, bool mine);
    uint64_t Hello(const uint32_t noise[4]); // Rx only: the random its next STARTUP has to name; noise for a new one

    static uint64_t OneWayHello(uint32_t count) { return ((uint64_t)UINT32_MAX << 32) | count; }
    static uint64_t StartupSession(const uint8_t* const buf40) { uint64_t id; memcpy(&id, buf40 + 28, 8); return id; } // the Tx's random of it
    static uint32_t StartupCycle(const uint8_t* const buf40) { uint32_t cycle; memcpy(&cycle, buf40 + 24, 4); return cycle; }

    // the MAC of a frame of the key exchange, of its header and data
    void PlainMac(uint8_t mac[CRYPTO_PLAIN_MAC_LEN], uint32_t cycle, const uint8_t* const header, uint8_t header_len, const uint8_t* const data, uint8_t len);
    bool PlainOk(const uint8_t mac[CRYPTO_PLAIN_MAC_LEN], uint32_t cycle, const uint8_t* const header, uint8_t header_len, const uint8_t* const data, uint8_t len);

    uint32_t one_way_count; // Rx only: the last one way session it took, to be stored

    bool ValidKeys(uint8_t slot = 0);
    bool SessionKeys(void) { return !_level || (_key_tx_set && _key_rx_set[0]); } // Rx: both, from a STARTUP

    uint8_t PrivacyLevel(void) { return _level; }
    uint8_t MacLen(void) { return _mac_len; }
    const uint8_t* HopKey(void) { return (_level) ? _hop_key : nullptr; }

    // buf: the header the MAC covers, the room for the MAC (MacLen()), the data; all in place
    // lane: which of two bonded radios, a frame of one is refused as the other's
    // false: this end has sealed one in that cycle or in a later one, and nothing goes out
    bool Seal(uint32_t cycle, uint8_t lane, uint8_t* const buf, uint8_t header_len, uint8_t data_len);
    bool Open(uint32_t cycle, uint8_t slot, uint8_t lane, uint8_t* const buf, uint8_t header_len, uint8_t data_len);

    // cycle: its beginning on the link's clock, in ms
    // for idle moments: a block of the key stream for this cycle's frames, or for the next one's where this one's are
    // through; frames: of two bonded lanes, or of so many receivers. False: there is nothing left to do
    bool Ahead(uint32_t cycle, uint32_t next, bool lanes, uint8_t receivers, uint8_t data_len);

    uint64_t SessionRandom(void) { return (_key_rx_set[0]) ? _receive_random[0] : 0; } // Rx only, only for reporting, no function

    uint32_t mac_errors;
    uint32_t replay_counts;

  private:
    struct tLast // the cycle of the last frame, each lane its own
    {
        bool any[2];
        uint32_t cycle[2];
        bool after(uint8_t lane, uint32_t c) const { return !any[lane & 1] || (int32_t)(c - cycle[lane & 1]) > 0; }
        void set(uint8_t lane, uint32_t c) { any[lane & 1] = true; cycle[lane & 1] = c; }
        void clear(void) { any[0] = any[1] = false; }
    };

    uint8_t _role;
    uint8_t _level;
    uint8_t _mac_len;
    bool _encrypts;

    bool _static_valid;
    uint8_t _static_key[32];
    uint8_t _hop_key[32];

    uint32_t _startup_cnt;

    uint64_t _transmit_random;
    uint8_t _key_tx[32];
    bool _key_tx_set;
    tLast _sealed;

    uint64_t _hello;
    uint32_t _hello_count;

    uint64_t _receive_random[CRYPTO_SLOT_NUM];
    uint8_t _key_rx[CRYPTO_SLOT_NUM][32];
    bool _key_rx_set[CRYPTO_SLOT_NUM];
    tLast _opened[CRYPTO_SLOT_NUM];

    tAhead* _ahead_tx; // the lanes
    tAhead* _ahead_rx; // the lanes, or the first receivers
    uint8_t _ahead_tx_num;
    uint8_t _ahead_rx_num;

    void _derive_key(uint8_t key[32], const char* const label, uint64_t random);
    static void _nonce(uint8_t nonce[12], uint32_t cycle, bool from_rx, uint8_t lane);
    bool _ahead_block(tAhead* const ahead, uint32_t cycle, const uint8_t key[32], bool from_rx, uint8_t lane, uint8_t blocks);
    const uint8_t* _stream(const tAhead* const ahead, uint32_t cycle, const uint8_t key[32], const uint8_t nonce[12], uint8_t* const blocks);
    void _stream_data(const uint8_t* const stream, uint8_t blocks, const uint8_t key[32], const uint8_t nonce[12], uint8_t* const data, uint8_t len);
    void _mac(uint8_t mac[16], const uint8_t block0[64], const uint8_t* const buf, uint8_t header_len, uint8_t data_len);
};


#endif // CRYPTO_H
