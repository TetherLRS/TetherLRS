//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Link simulation: what a simulated radio (node.cpp, a shared library) and the world around it (world.h) know of each
// other. Times are in ns of the world's clock.
#ifndef SIM_H
#define SIM_H
#pragma once


#include <stdint.h>


#define SIM_RADIO_NUM  2
#define SIM_FLRC       0 // in the place of a spreading factor: 650 kb/s
#define SIM_FLRC_1300  1
#define SIM_FSK_100    2
#define SIM_FSK_250    3
#define SIM_IS_LORA(sf) ((sf) > SIM_FSK_250)
#define SIM_SLOT_SIZE  0x140000 // of the flash's two places for a firmware
#define SIM_SPARE_SIZE 0x80000 // and of the rest of it, smaller than it is
#define SIM_ID_AT      0xB0 // what tells an image from others, in it


typedef struct
{
    int node;
    int radio;
    int64_t t0, t1; // the first symbol, the end
    int64_t cut; // when its sender was stopped before the end, 0: it was not
    int64_t preamble; // ns: who listens after half of it does not catch the frame
    double hz;
    uint16_t bw_khz;
    uint8_t sf;
    uint8_t fixed_len; // LoRa without a header: the listener has to know the length. 0: the header tells
    uint32_t sync; // FLRC's and FSK's sync word
    float dbm;
    uint8_t len;
    uint8_t data[256];
} tSimFrame;


typedef struct
{
    int64_t since;
    double hz;
    uint16_t bw_khz;
    uint8_t sf;
    uint8_t fixed_len;
    uint32_t sync;
} tSimListen;


typedef struct
{
    float rssi, snr;
    uint8_t len;
    uint8_t data[256];
} tSimHeard;


typedef struct
{
    int64_t t; // the start bit
    uint32_t baud;
    uint8_t c;
} tSimByte;


// the world's side of a node
typedef struct tSimHost
{
    int node;
    int64_t now;
    int64_t limit; // the others are behind: from here on it is their turn
    int64_t boot;
    double drift; // of the crystal, 1e-5 is 10 ppm fast
    int reset_reason; // esp_reset_reason_t
    bool restart; // the node asks for one
    uint8_t mac[6];
    int nvs_len;
    uint8_t nvs[1024];
    uint64_t nvs_update; // 0: not there
    uint8_t* slot[2];
    int slot_state[2]; // esp_ota_img_states_t
    int slot_boot, slot_running;
    uint8_t spare[SIM_SPARE_SIZE];
    int spare_erased; // sectors
    bool rtc_valid;
    uint8_t rtc[1024];
    int air_num; // frames in the air, or just over

    void (*yield)(struct tSimHost* h);
    void (*air_send)(struct tSimHost* h, const tSimFrame* f);
    void (*air_cut)(struct tSimHost* h, int radio); // what it sends stops here
    int64_t (*air_next)(struct tSimHost* h, int radio, const tSimListen* l); // the end of the next frame it will hear, or INT64_MAX
    bool (*air_heard)(struct tSimHost* h, int radio, const tSimListen* l, int64_t end, tSimHeard* f); // the one with that end
    float (*air_rssi)(struct tSimHost* h, int radio, double hz);
    uint32_t (*random)(struct tSimHost* h);
    bool (*uart_in)(struct tSimHost* h, uint32_t i, tSimByte* b); // the i-th byte that came on its serial port
    void (*uart_out)(struct tSimHost* h, uint8_t c, int64_t t, uint32_t baud);
    void (*fail)(struct tSimHost* h, const char* what);
} tSimHost;


// the node's side
typedef struct
{
    void (*start)(tSimHost* h);
    void (*loop)(void);
    void (*rtc_save)(void);
    bool (*set)(const char* name, const char* value); // a setting by its names, in RAM
    void (*store)(void); // the radio stores its settings and starts over with them
    int (*get)(const char* what, int i);
    void (*text)(const char* what, char* s, int len);
} tSimNode;

typedef const tSimNode* (*tSimNodeEntry)(void);


#endif // SIM_H
