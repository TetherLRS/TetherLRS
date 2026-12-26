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
#include "hot_code.h"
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


static bool same(const uint8_t* const a, const uint8_t* const b, uint8_t len) // it takes as long wherever they differ
{
    uint8_t diff = 0;
    for (uint8_t i = 0; i < len; i++) diff |= a[i] ^ b[i];
    return !diff;
}


static bool is_one_way(uint64_t hello) { return (hello >> 32) == UINT32_MAX; }


bool crypto_key_there(const uint8_t* const key, uint8_t len)
{
    for (uint8_t i = 0; i < len; i++) if (key[i] != 0x00 && key[i] != 0xFF) return true;
    return false;
}


uint8_t crypto_key_tag(const uint8_t bind_key[CRYPTO_BIND_KEY_LEN], const uint8_t link_key[32])
{
    bool link_key_set = crypto_key_there(link_key, 32);
    if (!link_key_set && !crypto_key_there(bind_key, CRYPTO_BIND_KEY_LEN)) return 0;
    uint8_t tag;
    crypto_blake2b(&tag, 1, (link_key_set) ? link_key : bind_key, (link_key_set) ? 32 : CRYPTO_BIND_KEY_LEN);
    return (tag) ? tag : 1;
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
    for (uint8_t i = 0; i < _ahead_tx_num; i++) _ahead_tx[i].blocks = 0;
}


void tCrypto::SetReceiveKey(uint8_t slot, uint64_t random)
{
    if (slot >= CRYPTO_SLOT_NUM) return;
    _receive_random[slot] = random;
    _derive_key(_key_rx[slot], "link", random);
    _key_rx_set[slot] = (random != UINT64_MAX);
    _opened[slot].clear();
    for (uint8_t i = 0; i < _ahead_rx_num; i++) _ahead_rx[i].blocks = 0;
}


// A STARTUP, in this format:
//  0 ..  7:  8 bytes the Tx's transmit random, the group's; encrypted
//  8 .. 15:  8 bytes the receiver's own random; encrypted
// 16 .. 23:  8 bytes the random of the receiver's last RX_HELLO
// 24 .. 27:  4 bytes the time of the cycle it is sent in
// 28 .. 39: 12 bytes startup-random | a count

// only Tx: for a FRAME_CMD_GET_RX_SETUPDATA_STARTUP to one slot
void tCrypto::SealStartup(uint8_t* const buf40, uint8_t slot, uint64_t hello, uint32_t cycle, uint64_t startup_random)
{
    if (slot >= CRYPTO_SLOT_NUM) slot = 0;

    memcpy(buf40, &_transmit_random, 8);
    memcpy(buf40 + 8, &_receive_random[slot], 8);
    memcpy(buf40 + 16, &hello, 8);
    memcpy(buf40 + 24, &cycle, 4);
    memcpy(buf40 + 28, &startup_random, 8);
    memcpy(buf40 + 36, &_startup_cnt, 4);
    _startup_cnt++;

    crypto_chacha20_ietf(buf40, buf40, 16, _static_key, buf40 + 28, 1);
}


// not every receiver has a source of true random numbers: hashed with the static key what comes out cannot be foreseen
// from outside, it only must not come twice
uint64_t tCrypto::Hello(const uint32_t noise[4])
{
uint8_t source[32 + 4 + 16];

    while (!_hello || is_one_way(_hello)) {
        _hello_count++;
        memcpy(source, _static_key, 32);
        memcpy(source + 32, &_hello_count, 4);
        memcpy(source + 36, noise, 16);
        crypto_blake2b((uint8_t*)&_hello, 8, source, sizeof(source));
    }
    return _hello;
}


// the header tells the direction and the slot
void tCrypto::PlainMac(uint8_t mac[CRYPTO_PLAIN_MAC_LEN], uint32_t cycle, const uint8_t* const header, uint8_t header_len, const uint8_t* const data, uint8_t len)
{
crypto_blake2b_ctx ctx;

    crypto_blake2b_keyed_init(&ctx, CRYPTO_PLAIN_MAC_LEN, _static_key, 32);
    crypto_blake2b_update(&ctx, (uint8_t*)&cycle, 4);
    crypto_blake2b_update(&ctx, header, header_len);
    crypto_blake2b_update(&ctx, data, len);
    crypto_blake2b_final(&ctx, mac);
}


bool tCrypto::PlainOk(const uint8_t mac[CRYPTO_PLAIN_MAC_LEN], uint32_t cycle, const uint8_t* const header, uint8_t header_len, const uint8_t* const data, uint8_t len)
{
uint8_t right[CRYPTO_PLAIN_MAC_LEN];

    PlainMac(right, cycle, header, header_len, data, len);
    return same(mac, right, CRYPTO_PLAIN_MAC_LEN);
}


// only Rx: called upon receive of a FRAME_CMD_GET_RX_SETUPDATA_STARTUP. Another receiver's brings no keys, but it proves
// the Tx and tells where it is
uint8_t tCrypto::OpenStartup(uint8_t* const buf40, bool mine)
{
uint64_t randoms[2]; // the group's, this receiver's
uint64_t hello;

    uint32_t cycle = StartupCycle(buf40);
    memcpy(&hello, buf40 + 16, 8);
    bool one_way = is_one_way(hello);

    crypto_chacha20_ietf((uint8_t*)randoms, buf40, 16, _static_key, buf40 + 28, 1);
    if (_key_rx_set[0] && randoms[0] == _receive_random[0] && (!mine || one_way || (_key_tx_set && randoms[1] == _transmit_random))) {
        if (!_opened[0].after(0, cycle) || !_opened[0].after(1, cycle)) return CRYPTO_STARTUP_REFUSED; // recorded
        for (uint8_t lane = 0; lane < 2; lane++) _opened[0].set(lane, cycle);
        return (mine) ? CRYPTO_STARTUP_SAME : CRYPTO_STARTUP_OTHERS;
    }

    if (one_way) { // the last session again only for a receiver that has started again meanwhile
        uint32_t count = hello;
        if (count < one_way_count || (count == one_way_count && _key_rx_set[0])) return CRYPTO_STARTUP_REFUSED;
        if (!mine) return CRYPTO_STARTUP_ASK;
        one_way_count = count;
    } else {
        if (!mine || !_hello || hello != _hello) return CRYPTO_STARTUP_ASK;
    }

    _hello = 0; // used up
    SetReceiveKey(0, randoms[0]);
    for (uint8_t lane = 0; lane < 2; lane++) _opened[0].set(lane, cycle); // the frames before it are old
    SetTransmitKey((one_way) ? UINT64_MAX : randoms[1]); // none, or two sessions could go out under one
    return CRYPTO_STARTUP_NEW_KEYS;
}


//-------------------------------------------------------
// Sealing and opening
//-------------------------------------------------------
// buf: header | 0/4/8/16 bytes mac | data

// not on the stack: the ESP8266 runs this with little of it left
static uint8_t crypto_block0[64]; // the first 32 bytes are the MAC's key, the others the first of the data's stream


// each end has a key of its own, and the nonce tells them apart all the same
void tCrypto::_nonce(uint8_t nonce[12], uint32_t cycle, bool from_rx, uint8_t lane)
{
    memset(nonce, 0, 12);
    memcpy(nonce, &cycle, 4);
    nonce[10] = lane;
    nonce[11] = (from_rx) ? 0xAA : 0x55;
}


// true: there was one to make
bool tCrypto::_ahead_block(tAhead* const ahead, uint32_t cycle, const uint8_t key[32], bool from_rx, uint8_t lane, uint8_t blocks)
{
uint8_t nonce[12];

    if (ahead->cycle != cycle) { ahead->cycle = cycle; ahead->blocks = 0; }
    if (ahead->blocks >= blocks) return false;
    _nonce(nonce, cycle, from_rx, lane);
    crypto_chacha20_ietf(ahead->stream + 64 * ahead->blocks, NULL, 64, key, nonce, ahead->blocks);
    ahead->blocks++;
    return true;
}


bool tCrypto::Ahead(uint32_t cycle, uint32_t next, bool lanes, uint8_t receivers, uint8_t data_len)
{
    if (!_level) return false;
    uint8_t blocks = (_encrypts) ? (32 + data_len + 63) / 64 : 1;
    if (blocks > CRYPTO_AHEAD_BLOCKS) blocks = CRYPTO_AHEAD_BLOCKS;

    for (uint8_t i = 0; i < 2; i++) {
        uint8_t lane = (lanes) ? i : 0;
        uint8_t slot = (lanes) ? 0 : i;
        if (i < _ahead_rx_num && i < ((lanes) ? 2 : receivers) && _key_rx_set[slot] &&
            _ahead_block(&_ahead_rx[i], (_opened[slot].after(lane, cycle)) ? cycle : next, _key_rx[slot], _role == TX, lane, blocks)) return true;
        if (i < _ahead_tx_num && i < ((lanes) ? 2 : 1) && _key_tx_set &&
            _ahead_block(&_ahead_tx[i], (_sealed.after(lane, cycle)) ? cycle : next, _key_tx, _role == RX, lane, blocks)) return true;
    }
    return false;
}


// the stream for a frame, from its MAC's key on, and how much of it there is: what was made ahead, or a block made now
const uint8_t* tCrypto::_stream(const tAhead* const ahead, uint32_t cycle, const uint8_t key[32], const uint8_t nonce[12], uint8_t* const blocks)
{
    if (ahead && ahead->blocks && ahead->cycle == cycle) {
        *blocks = ahead->blocks;
        return ahead->stream;
    }
    crypto_chacha20_ietf(crypto_block0, NULL, 64, key, nonce, 0);
    *blocks = 1;
    return crypto_block0;
}


// encrypts and decrypts alike
void tCrypto::_stream_data(const uint8_t* const stream, uint8_t blocks, const uint8_t key[32], const uint8_t nonce[12], uint8_t* const data, uint8_t len)
{
    if (!_encrypts) return;
    uint8_t there = 64 * blocks - 32;
    uint8_t n = (len < there) ? len : there;
    for (uint8_t i = 0; i < n; i++) data[i] ^= stream[32 + i];
    if (len > there) crypto_chacha20_ietf(data + there, data + there, len - there, key, nonce, blocks);
}


void tCrypto::_mac(uint8_t mac[16], const uint8_t block0[64], const uint8_t* const buf, uint8_t header_len, uint8_t data_len)
{
static crypto_poly1305_ctx ctx; // see crypto_block0

    crypto_poly1305_init(&ctx, block0);
    crypto_poly1305_update(&ctx, buf, header_len);
    crypto_poly1305_update(&ctx, buf + header_len + _mac_len, data_len);
    crypto_poly1305_final(&ctx, mac);
}


HOT_CODE bool tCrypto::Seal(uint32_t cycle, uint8_t lane, uint8_t* const buf, uint8_t header_len, uint8_t data_len)
{
uint8_t nonce[12];
uint8_t mac[16];

    if (!_level) return true;
    if (!_key_tx_set || !_sealed.after(lane, cycle)) return false;
    _sealed.set(lane, cycle);

    _nonce(nonce, cycle, _role == RX, lane);
    uint8_t blocks;
    const uint8_t* stream = _stream((lane < _ahead_tx_num) ? &_ahead_tx[lane] : nullptr, cycle, _key_tx, nonce, &blocks);
    _stream_data(stream, blocks, _key_tx, nonce, buf + header_len + _mac_len, data_len);
    _mac(mac, stream, buf, header_len, data_len);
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

    _nonce(nonce, cycle, _role == TX, lane);
    uint8_t blocks;
    const uint8_t* stream = _stream((slot + lane < _ahead_rx_num) ? &_ahead_rx[slot + lane] : nullptr, cycle, _key_rx[slot], nonce, &blocks);
    _mac(mac, stream, buf, header_len, data_len);
    if (!same(buf + header_len, mac, _mac_len)) {
        mac_errors++;
        return false;
    }
    _opened[slot].set(lane, cycle);

    _stream_data(stream, blocks, _key_rx[slot], nonce, buf + header_len + _mac_len, data_len);
    return true;
}
