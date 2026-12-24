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


// in the order of PRIVACY_ENUM
static const struct { uint8_t mac_len; bool encrypts; } crypto_levels[] = {
    { 0, false }, // off
    { 8, false }, // signed
    { 4, true }, // light
    { 8, true }, // strong
    { 16, true }, // max
};

#define CRYPTO_LEVEL_NUM  (sizeof(crypto_levels) / sizeof(crypto_levels[0]))


bool crypto_key_there(const uint8_t* const key, uint8_t len)
{
    for (uint8_t i = 0; i < len; i++) if (key[i] != 0x00 && key[i] != 0xFF) return true;
    return false;
}


//-------------------------------------------------------
// Keys
//-------------------------------------------------------

void tCrypto::Init(uint8_t role, const char* const bind_phrase, const uint8_t bind_key[CRYPTO_BIND_KEY_LEN], const uint8_t link_key[32],
                   uint8_t privacy_level)
{
    _role = role;
    _level = (privacy_level < CRYPTO_LEVEL_NUM) ? privacy_level : 0;
    _mac_len = crypto_levels[_level].mac_len;
    _encrypts = crypto_levels[_level].encrypts;

    bool link_key_set = crypto_key_there(link_key, 32);
    uint8_t source[8 + 6 + CRYPTO_BIND_KEY_LEN + 32] = {};
    memcpy(source, "TLRS key", 8);
    memcpy(source + 8, bind_phrase, 6);
    if (link_key_set) { // the air bind's key is not needed then, so radios flashed alike pair up
        memcpy(source + 8 + 6 + CRYPTO_BIND_KEY_LEN, link_key, 32);
    } else {
        memcpy(source + 8 + 6, bind_key, CRYPTO_BIND_KEY_LEN);
    }
    crypto_blake2b(_static_key, 32, source, sizeof(source));
    _derive_key(_hop_key, "hops", 0);

    _static_valid = link_key_set || crypto_key_there(bind_key, CRYPTO_BIND_KEY_LEN);
    _hello_count = 0;
    _startup_cnt = 0;

    Restart();
}


// at a restart of the link the keys are dealt afresh, and no frame is sealed or opened until they are
void tCrypto::Restart(void)
{
    _transmit_random = 0;
    _key_tx_set = false;
    _sealed.clear();
    _hello = 0;

    for (uint8_t slot = 0; slot < CRYPTO_SLOT_NUM; slot++) {
        _receive_random[slot] = 0;
        _key_rx_set[slot] = false;
        _opened[slot].clear();
    }

    // statistics
    mac_errors = 0;
    replay_counts = 0;
}


// the Tx can connect a slot once it holds its own key and that slot's; the Rx gets both from the Tx's STARTUP
bool tCrypto::ValidKeys(uint8_t slot)
{
    if (!_level) return true;
    if (!_static_valid) return false;
    if (_role == TX) return _key_tx_set && (slot < CRYPTO_SLOT_NUM) && _key_rx_set[slot];
    return true;
}


void tCrypto::_derive_key(uint8_t key[32], const char* const label, uint64_t random)
{
uint8_t source[32 + 4 + 8];

    memcpy(source, _static_key, 32);
    memcpy(source + 32, label, 4);
    memcpy(source + 36, &random, 8);
    crypto_blake2b(key, 32, source, sizeof(source));
}


void tCrypto::SetTransmitKey(uint64_t random)
{
    _transmit_random = random;
    _derive_key(_key_tx, "link", random);
    _key_tx_set = (random != UINT64_MAX);
    _sealed.clear(); // no key comes back once it was left
}


void tCrypto::SetReceiveKey(uint8_t slot, uint64_t random)
{
    if (slot >= CRYPTO_SLOT_NUM) return;
    _receive_random[slot] = random;
    _derive_key(_key_rx[slot], "link", random);
    _key_rx_set[slot] = (random != UINT64_MAX);
    _opened[slot].clear();
}


// A STARTUP, in this format:
//  0 ..  7:  8 bytes the Tx's transmit random, the group's; encrypted
//  8 .. 15:  8 bytes the receiver's own random; encrypted
// 16 .. 23:  8 bytes the random of the receiver's last RX_HELLO
// 24 .. 27:  4 bytes the cycle it is sent in
// 28 .. 39: 12 bytes startup-random | a count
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
void tCrypto::SealStartup(uint8_t* const buf48, uint8_t slot, uint64_t hello, uint32_t cycle, uint64_t startup_random)
{
uint8_t nonce[12];
uint8_t mac[16];

    if (slot >= CRYPTO_SLOT_NUM) slot = 0;

    memcpy(buf48, &_transmit_random, 8);
    memcpy(buf48 + 8, &_receive_random[slot], 8);
    memcpy(buf48 + 16, &hello, 8);
    memcpy(buf48 + 24, &cycle, 4);
    memcpy(buf48 + 28, &startup_random, 8);
    memcpy(buf48 + 36, &_startup_cnt, 4);
    _startup_cnt++;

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


// good for that cycle and slot alone
void tCrypto::HelloMac(uint8_t mac[CRYPTO_HELLO_MAC_LEN], uint64_t hello, uint32_t cycle, uint8_t slot)
{
uint8_t source[8 + 4 + 1];

    memcpy(source, &hello, 8);
    memcpy(source + 8, &cycle, 4);
    source[12] = slot;
    crypto_blake2b_keyed(mac, CRYPTO_HELLO_MAC_LEN, _static_key, 32, source, sizeof(source));
}


// only Rx: called upon receive of a FRAME_CMD_GET_RX_SETUPDATA_STARTUP
uint8_t tCrypto::OpenStartup(uint8_t* const buf48, uint8_t slot, bool linked, uint32_t* const cycle)
{
uint8_t nonce[12];
uint8_t mac[16];
uint64_t randoms[2]; // the group's, this receiver's
uint64_t hello;

    startup_mac(mac, nonce, _static_key, buf48, slot);
    if (memcmp(buf48 + 40, mac, 8) != 0) return CRYPTO_STARTUP_REFUSED;

    memcpy(cycle, buf48 + 24, 4);
    crypto_chacha20_ietf((uint8_t*)randoms, buf48, 16, _static_key, nonce, 1);
    if (_key_rx_set[0] && _key_tx_set && randoms[0] == _receive_random[0] && randoms[1] == _transmit_random) {
        if (!_opened[0].after(0, *cycle) || !_opened[0].after(1, *cycle)) return CRYPTO_STARTUP_REFUSED; // recorded
        for (uint8_t lane = 0; lane < 2; lane++) _opened[0].set(lane, *cycle);
        return CRYPTO_STARTUP_SAME; // a repeat
    }

    memcpy(&hello, buf48 + 16, 8);
    bool fresh = (hello == CRYPTO_HELLO_ONE_WAY) ? !linked : (_hello && hello == _hello);
    if (!fresh) return CRYPTO_STARTUP_ASK;

    _hello = 0; // used up
    SetReceiveKey(0, randoms[0]);
    for (uint8_t lane = 0; lane < 2; lane++) _opened[0].set(lane, *cycle); // the frames before it are old
    SetTransmitKey(randoms[1]);
    return CRYPTO_STARTUP_NEW_KEYS;
}


//-------------------------------------------------------
// Sealing and opening
//-------------------------------------------------------
// buf: header | 0/4/8/16 bytes mac | data

// not on the stack: the ESP8266 runs this with little of it left
static uint8_t crypto_block0[64]; // the first 32 bytes are the MAC's key, the others the first of the data's stream


// each end has a key of its own, and the nonce tells them apart all the same
void tCrypto::_start_stream(uint8_t block0[64], uint8_t nonce[12], const uint8_t key[32], uint32_t cycle, bool from_rx, uint8_t lane)
{
    memset(nonce, 0, 12);
    memcpy(nonce, &cycle, 4);
    nonce[10] = lane;
    nonce[11] = (from_rx) ? 0xAA : 0x55;
    crypto_chacha20_ietf(block0, NULL, 64, key, nonce, 0);
}


// encrypts and decrypts alike
void tCrypto::_stream_data(const uint8_t block0[64], const uint8_t key[32], uint8_t nonce[12], uint8_t* const data, uint8_t len)
{
    if (!_encrypts) return;
    uint8_t n = (len < 32) ? len : 32;
    for (uint8_t i = 0; i < n; i++) data[i] ^= block0[32 + i];
    if (len > 32) crypto_chacha20_ietf(data + 32, data + 32, len - 32, key, nonce, 1);
}


void tCrypto::_mac(uint8_t mac[16], const uint8_t block0[64], const uint8_t* const buf, uint8_t header_len, uint8_t data_len)
{
static crypto_poly1305_ctx ctx; // see crypto_block0

    crypto_poly1305_init(&ctx, block0);
    crypto_poly1305_update(&ctx, buf, header_len);
    crypto_poly1305_update(&ctx, buf + header_len + _mac_len, data_len);
    crypto_poly1305_final(&ctx, mac);
}


bool tCrypto::Seal(uint32_t cycle, uint8_t lane, uint8_t* const buf, uint8_t header_len, uint8_t data_len)
{
uint8_t nonce[12];
uint8_t mac[16];

    if (!_level) return true;
    if (!_key_tx_set || !_sealed.after(lane, cycle)) return false;
    _sealed.set(lane, cycle);

    _start_stream(crypto_block0, nonce, _key_tx, cycle, _role == RX, lane);
    _stream_data(crypto_block0, _key_tx, nonce, buf + header_len + _mac_len, data_len);
    _mac(mac, crypto_block0, buf, header_len, data_len);
    memcpy(buf + header_len, mac, _mac_len);
    return true;
}


bool tCrypto::Open(uint32_t cycle, uint8_t slot, uint8_t lane, uint8_t* const buf, uint8_t header_len, uint8_t data_len)
{
uint8_t nonce[12];
uint8_t mac[16];

    if (!_level) return true;
    if (slot >= CRYPTO_SLOT_NUM || !_key_rx_set[slot]) return false;
    if (!_opened[slot].after(lane, cycle)) { // it was recorded
        replay_counts++;
        return false;
    }

    _start_stream(crypto_block0, nonce, _key_rx[slot], cycle, _role == TX, lane);
    _mac(mac, crypto_block0, buf, header_len, data_len);
    uint8_t diff = 0;
    for (uint8_t i = 0; i < _mac_len; i++) diff |= buf[header_len + i] ^ mac[i];
    if (diff) {
        mac_errors++;
        return false;
    }
    _opened[slot].set(lane, cycle);

    _stream_data(crypto_block0, _key_rx[slot], nonce, buf + header_len + _mac_len, data_len);
    return true;
}
