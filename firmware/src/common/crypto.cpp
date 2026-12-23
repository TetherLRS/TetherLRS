//*******************************************************
// Copyright (c) MLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// OlliW @ www.olliw.eu
// TetherLRS changes: Copyright (c) TetherLRS project
//*******************************************************
// CRYPTO
//*******************************************************


#include <stdlib.h>
#include <string.h>
#include "crypto.h"
#include "thirdparty/monocypher/src/monocypher.h"


#define NONCE_LEN       3
#define MAC_LEN         3
#define LVL3_NONCE_LEN  4
#define LVL3_MAC_LEN    8

#define STATIC_SOURCE_LEN  78


#if LVL3_NONCE_LEN + LVL3_MAC_LEN != CRYPTO_NONCE_MAX_LEN
#error CRYPTO_NONCE_MAX_LEN incompatible with nonce and MAC defines!
#endif


typedef struct {
    uint8_t nonce_len;
    uint8_t mac_len;
} crypto_level_t;


const crypto_level_t crypto_list[] = {
    { .nonce_len = 0,               .mac_len = 0            }, // nothing
    { .nonce_len = NONCE_LEN,       .mac_len = 0            }, // level 1: only encryption
    { .nonce_len = NONCE_LEN,       .mac_len = MAC_LEN      }, // level 2: encryption + authentication
    { .nonce_len = LVL3_NONCE_LEN,  .mac_len = LVL3_MAC_LEN }, // level 3: stronger encryption + authentication
};


#define PRIVACY_LEVEL_NUM  (sizeof(crypto_list)/sizeof(crypto_level_t))


//-------------------------------------------------------
// Crypto API
//-------------------------------------------------------

void tCrypto::Init(
    uint8_t role,
    char* const bind_phrase, uint8_t tx_uid[12], uint64_t tx_random,
    uint8_t privacy_level, const uint8_t* const link_key)
{
    _role = role;

    _privacy_level = 0;
    if (privacy_level < PRIVACY_LEVEL_NUM) _privacy_level = privacy_level;

    _nonce_len = crypto_list[_privacy_level].nonce_len;
    _mac_len = crypto_list[_privacy_level].mac_len;

    // static secrets

    bool link_key_set = false;
    for (uint8_t i = 0; i < 32; i++) { if (link_key[i]) link_key_set = true; }

    memset(_static_source, 0, sizeof(_static_source));
    memcpy(_static_source,                   "TLRS key",    8); //  8 bytes
    memcpy(_static_source + 8,               bind_phrase,   6); //  6 bytes
    if (!link_key_set) { // with a link key the air bind's material is not needed, so radios flashed alike pair up
        memcpy(_static_source + 8 + 6,       tx_uid,       12); // 12 bytes
        memcpy(_static_source + 8 + 6 + 12,  &tx_random,    8); //  8 bytes // sum 34 bytes
    }
    memcpy(_static_source + 46,              link_key,     32); // 32 bytes // sum 78 bytes, all zero when no key was set

    crypto_blake2b(_static_key, 32, _static_source, STATIC_SOURCE_LEN); // construct static key

    _static_valid = link_key_set || (tx_random != UINT64_MAX);
    _hello_count = 0;

    Restart();
}


// the session's secrets go, the static ones stay: at a restart of the link the keys are dealt afresh
void tCrypto::Restart(void)
{
    _startup_nonce_u32 = 0;

    // no frame is sealed or opened until the keys are dealt

    _transmit_random = 0;
    _key_tx_set = false;
    _nonce_u32 = 0;
    _hello = 0;

    for (uint8_t slot = 0; slot < CRYPTO_SLOT_NUM; slot++) {
        _receive_random[slot] = 0;
        _key_rx_set[slot] = false;
        _nonce_u32_last_received[slot] = 0;
    }

    // statistics
    mac_errors = 0;
    replay_counts = 0;
}


// the Tx can connect a slot once it holds its own key and that slot's; the Rx gets both from the Tx's STARTUP
bool tCrypto::ValidKeys(uint8_t slot)
{
    if (!_privacy_level) return true;
    if (!_static_valid) return false;
    if (_role == TX) return _key_tx_set && (slot < CRYPTO_SLOT_NUM) && _key_rx_set[slot];
    return true;
}


//-- session keys

void tCrypto::_derive_key(uint8_t key[32], uint64_t random)
{
uint8_t key_source[96]; // 78 + 8 = 86

    memcpy(key_source,                     _static_source, STATIC_SOURCE_LEN);
    memcpy(key_source + STATIC_SOURCE_LEN, &random,        8);

    crypto_blake2b(key, 32, key_source, STATIC_SOURCE_LEN + 8);
}


void tCrypto::SetTransmitKey(uint64_t random)
{
    _transmit_random = random;
    _derive_key(_key_tx, random);
    _key_tx_set = (random != UINT64_MAX);
    _nonce_u32 = 0; // no key comes back once it was left
}


void tCrypto::SetReceiveKey(uint8_t slot, uint64_t random)
{
    if (slot >= CRYPTO_SLOT_NUM) return;
    _receive_random[slot] = random;
    _derive_key(_key_rx[slot], random);
    _key_rx_set[slot] = (random != UINT64_MAX);
    _nonce_u32_last_received[slot] = 0;
}


// A STARTUP, in this format:
//  0 ..  7:  8 bytes the Tx's transmit random, the group's; encrypted
//  8 .. 15:  8 bytes the receiver's own random; encrypted
// 16 .. 23:  8 bytes the random of the receiver's last RX_HELLO
// 24 .. 27:  4 bytes the last nonce the Tx used
// 28 .. 39: 12 bytes startup-random | bind-random + a count
// 40 .. 47:  8 bytes mac, over all of the above

// the slot goes into the nonce the keys come from: moved to another slot, the STARTUP fails there
static void startup_mac(uint8_t mac[16], uint8_t nonce[12], const uint8_t key[32], const uint8_t* const buf48, uint8_t slot)
{
uint8_t poly1305_key[32];

    memcpy(nonce, buf48 + 28, 12);
    nonce[11] ^= slot;
    crypto_chacha20_ietf(poly1305_key, NULL, 32, key, nonce, 0);
    crypto_poly1305(mac, buf48, 40, poly1305_key);
}


// only Tx: for a FRAME_CMD_GET_RX_SETUPDATA_STARTUP to one slot
void tCrypto::SealStartup(uint8_t* const buf48, uint8_t slot, uint64_t hello, uint64_t startup_random, uint64_t bind_random)
{
uint8_t nonce[12];
uint8_t mac[16];

    if (slot >= CRYPTO_SLOT_NUM) slot = 0;

    bind_random += _startup_nonce_u32;
    _startup_nonce_u32++; // ready it for next use

    memcpy(buf48, &_transmit_random, 8);
    memcpy(buf48 + 8, &_receive_random[slot], 8);
    memcpy(buf48 + 16, &hello, 8);
    memcpy(buf48 + 24, &_nonce_u32, 4);
    memcpy(buf48 + 28, &startup_random, 8);
    memcpy(buf48 + 36, &bind_random, 4);

    memcpy(nonce, buf48 + 28, 12);
    nonce[11] ^= slot;
    crypto_chacha20_ietf(buf48, buf48, 16, _static_key, nonce, 1);

    startup_mac(mac, nonce, _static_key, buf48, slot);
    memcpy(buf48 + 40, mac, 8);
}


// not every receiver has a source of true random numbers: hashed with the static key what comes out cannot be foreseen
// from outside, it only must not come twice
uint64_t tCrypto::Hello(const uint32_t noise[4])
{
uint8_t source[32 + 4 + 16];

    while (!_hello || _hello == CRYPTO_HELLO_ONE_WAY) {
        _hello_count++;
        memcpy(source, _static_key, 32);
        memcpy(source + 32, &_hello_count, 4);
        memcpy(source + 36, noise, 16);
        crypto_blake2b((uint8_t*)&_hello, 8, source, sizeof(source));
    }
    return _hello;
}


// only Rx: called upon receive of a FRAME_CMD_GET_RX_SETUPDATA_STARTUP
uint8_t tCrypto::OpenStartup(uint8_t* const buf48, uint8_t slot, bool linked)
{
uint8_t nonce[12];
uint8_t mac[16];
uint64_t randoms[2]; // the group's, this receiver's
uint64_t hello;

    startup_mac(mac, nonce, _static_key, buf48, slot);
    if (memcmp(buf48 + 40, mac, 8) != 0) return CRYPTO_STARTUP_REFUSED;

    crypto_chacha20_ietf((uint8_t*)randoms, buf48, 16, _static_key, nonce, 1);
    if (_key_rx_set[0] && _key_tx_set && randoms[0] == _receive_random[0] && randoms[1] == _transmit_random) {
        return CRYPTO_STARTUP_SAME; // a repeat
    }

    memcpy(&hello, buf48 + 16, 8);
    bool fresh = (hello == CRYPTO_HELLO_ONE_WAY) ? !linked : (_hello && hello == _hello);
    if (!fresh) return CRYPTO_STARTUP_ASK;

    _hello = 0; // used up
    SetReceiveKey(0, randoms[0]);
    memcpy(&_nonce_u32_last_received[0], buf48 + 24, 4);
    SetTransmitKey(randoms[1]);
    return CRYPTO_STARTUP_NEW_KEYS;
}


//-- API miscellaneous

bool tCrypto::NonceRunsOut(void)
{
    if (!_nonce_len || _nonce_len >= 4) return false; // 4 bytes last years
    return (_nonce_u32 >= (1UL << (8 * _nonce_len)) - (1UL << 20)); // over an hour ahead, at any frame rate
}


uint16_t tCrypto::NonceLen(void)
{
    if (!_privacy_level) return 0; // no encryption

    return _nonce_len + _mac_len;
}


//-------------------------------------------------------
// Sealing and opening
//-------------------------------------------------------
// buf: header | 0/3/8 bytes mac | 3/4 bytes nonce | data

// not on the stack: the ESP8266 runs this with little of it left
static uint8_t crypto_block0[64]; // the first 32 bytes are the MAC's key, the others the first of the data's stream


void tCrypto::_nonce_set(uint8_t nonce[12], const uint8_t* const nonce_sent, bool from_rx, uint8_t lane)
{
    memset(nonce, 0, 12);
    memcpy(nonce, nonce_sent, _nonce_len);
    nonce[10] = lane;
    nonce[11] = (from_rx) ? 0xAA : 0x55; // level 1 has no MAC: neither end's frame may pass for the other's
}


// encrypts and decrypts alike
void tCrypto::_key_stream(uint8_t block0[64], const uint8_t key[32], uint8_t nonce[12], uint8_t* const data, uint8_t len)
{
    uint8_t n = (len < 32) ? len : 32;
    for (uint8_t i = 0; i < n; i++) data[i] ^= block0[32 + i];
    if (len > 32) crypto_chacha20_ietf(data + 32, data + 32, len - 32, key, nonce, 1);
}


void tCrypto::_mac(uint8_t mac[16], const uint8_t block0[64], const uint8_t* const buf, uint8_t header_len, uint8_t data_len)
{
static crypto_poly1305_ctx ctx; // see crypto_block0

    crypto_poly1305_init(&ctx, block0);
    crypto_poly1305_update(&ctx, buf, header_len);
    crypto_poly1305_update(&ctx, buf + header_len + _mac_len, _nonce_len + data_len);
    crypto_poly1305_final(&ctx, mac);
}


void tCrypto::Seal(uint8_t lane, uint8_t* const buf, uint8_t header_len, uint8_t data_len)
{
uint8_t nonce[12];
uint8_t mac[16];

    if (!_privacy_level) return; // no encryption

    _nonce_u32++;
    memcpy(buf + header_len + _mac_len, &_nonce_u32, _nonce_len);
    _nonce_set(nonce, buf + header_len + _mac_len, _role == RX, lane);

    crypto_chacha20_ietf(crypto_block0, NULL, 64, _key_tx, nonce, 0);
    _key_stream(crypto_block0, _key_tx, nonce, buf + header_len + _mac_len + _nonce_len, data_len);
    if (_mac_len) {
        _mac(mac, crypto_block0, buf, header_len, data_len);
        memcpy(buf + header_len, mac, _mac_len);
    }
}


bool tCrypto::Open(uint8_t slot, uint8_t lane, uint8_t* const buf, uint8_t header_len, uint8_t data_len)
{
uint8_t nonce[12];
uint8_t mac[16];
uint32_t nonce_u32;

    if (!_privacy_level) return true; // no encryption
    if (slot >= CRYPTO_SLOT_NUM || !_key_rx_set[slot]) return false;

    nonce_u32 = 0;
    memcpy(&nonce_u32, buf + header_len + _mac_len, _nonce_len);
    _nonce_set(nonce, buf + header_len + _mac_len, _role == TX, lane);

    crypto_chacha20_ietf(crypto_block0, NULL, 64, _key_rx[slot], nonce, 0);
    if (_mac_len) {
        _mac(mac, crypto_block0, buf, header_len, data_len);
        if (memcmp(buf + header_len, mac, _mac_len) != 0) {
            mac_errors++;
            return false;
        }
        // the other end counts up with every frame, so one that is not above the last was recorded
        if (nonce_u32 <= _nonce_u32_last_received[slot]) {
            replay_counts++;
            return false;
        }
        _nonce_u32_last_received[slot] = nonce_u32;
    }

    _key_stream(crypto_block0, _key_rx[slot], nonce, buf + header_len + _mac_len + _nonce_len, data_len);
    return true;
}
