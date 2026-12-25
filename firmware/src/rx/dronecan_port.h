//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.de.html
// After mLRS's DroneCAN interface, Copyright (c) MLRS project, OlliW @ www.olliw.eu; the node id allocation after the
// example of the UAVCAN and libcanard projects, by Pavel Kirienko
//*******************************************************
// The receiver's CAN port: serial data in a DroneCAN bus's tunnel.Targetted messages, as ArduPilot has it
//*******************************************************
// The autopilot opens the tunnel, with a first message to this node; the answers go to whoever sent it. A message carries
// up to 120 bytes and is cut into CAN frames, 19 of them on a classic bus. The next one is made only when the last frame
// of the one before is out: what comes meanwhile goes together, and libcanard's memory holds one at a time.
// The receiver is node 68 where it carries serial data, for ArduPilot wants to know it beforehand. Else it asks the
// autopilot for a number, and is only seen on the bus.
#ifndef DRONECAN_PORT_H
#define DRONECAN_PORT_H
#pragma once


#ifdef USE_DRONECAN

#include "main.h"
#if (PLL_PLLN != 80) || (PLL_PLLQ != RCC_PLLQ_DIV4)
  #error The CAN port needs a clock of 80 MHz, as ArduPilot has: see SystemClock_Config()
#endif

#include "../modules/stm32-dronecan-lib/stm32-dronecan-driver.h"
#include "../modules/stm32-dronecan-lib/stm32-dronecan-protocol.h"
#include "../common/dronecan/out/include/uavcan.protocol.NodeStatus.h"
#include "../common/dronecan/out/include/uavcan.protocol.GetNodeInfo.h"
#include "../common/dronecan/out/include/uavcan.protocol.dynamic_node_id.Allocation.h"
#include "../common/dronecan/out/include/uavcan.tunnel.Targetted.h"
#include "../common/libs/fifo.h"

extern volatile uint32_t millis32(void);
extern uint64_t micros64(void);
extern tSetup Setup;
extern tGlobalConfig Config;

#ifndef DRONECAN_USE_RX_ISR
  #error DRONECAN_USE_RX_ISR not defined !
#endif
#if FDCAN_IRQ_PRIORITY != DRONECAN_IRQ_PRIORITY
  #error FDCAN_IRQ_PRIORITY not eq DRONECAN_IRQ_PRIORITY !
#endif


#define DRONECAN_POOL_SIZE     4096 // 32 blocks of 128 bytes
#define DRONECAN_BUF_SIZE      512 // the largest message made here
#define DRONECAN_TUNNEL_MAX    120 // bytes in one message
#define DRONECAN_TUNNEL_MS     500 // an empty one says that this end is still there


class tRxDroneCan : public tSerialBase
{
  public:
    void Begin(uint8_t serial_port);
    void Listen(void); // just before the main loop
    void Tick_ms(void);
    void Do(void);

    // the serial port's data
    void putbuf(uint8_t* const buf, uint16_t len) override { to_fc.PutBuf(buf, len); }
    bool full(void) override { return to_fc.IsFull(); }
    uint16_t tx_room(void) override { return to_fc.Room(); }
    bool available(void) override { return from_fc.Available() > 0; }
    char getc(void) override { return from_fc.Get(); }
    uint16_t getbuf(uint8_t* const buf, uint16_t len_max) override { return from_fc.GetBuf(buf, len_max); }
    void flush(void) override { from_fc.Flush(); to_fc.Flush(); }
    uint16_t bytes_available(void) override { return from_fc.Available(); }

    bool serial_on; // the serial data goes here, not only the node's status

    // what libcanard calls
    bool Wants(uint16_t type, CanardTransferType transfer, uint64_t* const signature);
    void Received(CanardRxTransfer* const transfer);

  private:
    void open_bus(bool fd);
    bool has_id(void) { return canardGetLocalNodeID(&canard) != CANARD_BROADCAST_NODE_ID; }
    void set_filters(void);
    void broadcast(uint64_t signature, uint16_t type, uint8_t* const id, uint8_t priority, uint16_t len);

    void ask_for_id(void);
    void ask_again_in(uint32_t ms);
    void id_answer(CanardRxTransfer* const transfer);
    void send_status(void);
    void send_info(CanardRxTransfer* const transfer);
    void send_tunnel(void);
    void tunnel_message(CanardRxTransfer* const transfer);

    CanardInstance canard;
    uint8_t pool[DRONECAN_POOL_SIZE] ALIGNED8_ATTR; // libcanard keeps 64 bit fields in it

    uint16_t tick_1hz;
    uint8_t status_id, tunnel_id, ask_id; // each kind of message counts its transfers

    bool has_filters; // for the time after it has its number
    uint32_t ask_at_ms;
    uint8_t uid_confirmed; // bytes of its unique id the allocator has repeated
    uint32_t random;

    uint8_t fc_node; // 0: none has opened the tunnel
    uint32_t tunnel_sent_ms;
    tFifo<uint8_t, RX_SERIAL_RXBUFSIZE> from_fc; // as large as a UART's
    tFifo<uint8_t, RX_SERIAL_TXBUFSIZE> to_fc;

    union { // not on the stack
        struct uavcan_protocol_NodeStatus status;
        struct uavcan_protocol_GetNodeInfoResponse info;
        struct uavcan_tunnel_Targetted tunnel;
    } msg;
    uint8_t buf[DRONECAN_BUF_SIZE];
};

tRxDroneCan dronecan;

static_assert(DRONECAN_BUF_SIZE >= UAVCAN_PROTOCOL_NODESTATUS_MAX_SIZE, "DRONECAN_BUF_SIZE too small");
static_assert(DRONECAN_BUF_SIZE >= UAVCAN_PROTOCOL_GETNODEINFO_RESPONSE_MAX_SIZE, "DRONECAN_BUF_SIZE too small");
static_assert(DRONECAN_BUF_SIZE >= UAVCAN_TUNNEL_TARGETTED_MAX_SIZE, "DRONECAN_BUF_SIZE too small");
static_assert(sizeof(((struct uavcan_tunnel_Targetted*)0)->buffer.data) >= DRONECAN_TUNNEL_MAX, "DRONECAN_TUNNEL_MAX too large");


static bool dronecan_wants(const CanardInstance* const ins, uint64_t* const signature, uint16_t type, CanardTransferType transfer, uint8_t source)
{
    return dronecan.Wants(type, transfer, signature);
}

static void dronecan_received(CanardInstance* const ins, CanardRxTransfer* const transfer) { dronecan.Received(transfer); }


static void dronecan_uid(uint8_t uid[DC_UNIQUE_ID_LEN]) // the chip's 12 bytes and its kind, as ArduPilot does
{
    uint32_t cpu_id = mcu_cpu_id();
    mcu_uid(uid);
    memcpy(uid + 12, &cpu_id, 4);
}


//-------------------------------------------------------
// The bus
//-------------------------------------------------------

#ifdef CAN_USE_FDCAN2_PB12PB13
  #define DRONECAN_BUS  DC_HAL_CAN2
  #define CAN_RX_IO     IO_PB12
  #define CAN_TX_IO     IO_PB13
#else
  #define DRONECAN_BUS  DC_HAL_CAN1
  #define CAN_RX_IO     IO_PA11
  #define CAN_TX_IO     IO_PA12
#endif


void tRxDroneCan::open_bus(bool fd)
{
    gpio_init_af(CAN_RX_IO, IO_MODE_OUTPUT_ALTERNATE_PP, IO_AF_9, IO_SPEED_VERYFAST);
    gpio_init_af(CAN_TX_IO, IO_MODE_OUTPUT_ALTERNATE_PP, IO_AF_9, IO_SPEED_VERYFAST);

    LL_RCC_SetFDCANClockSource(LL_RCC_FDCAN_CLKSOURCE_PLL);
    LL_RCC_PLL_EnableDomain_48M();
    LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_FDCAN);
    uint32_t clock = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_FDCAN);

    tDcHalCanTimings timings;
    tDcHalCanDataTimings data_timings;
    if (dc_hal_compute_timings(clock, 1000000, &timings) < 0) return;
    if (fd && dc_hal_compute_data_timings(clock, 4000000, &data_timings) < 0) return;
    dc_hal_init(DRONECAN_BUS, &timings, (fd) ? &data_timings : nullptr, DC_HAL_IFACE_MODE_AUTOMATIC_TX_ABORT_ON_ERROR);
}


void tRxDroneCan::Begin(uint8_t serial_port)
{
    serial_on = RX_SERIAL_PORT_IS_CAN(serial_port);
    tick_1hz = 0;
    status_id = tunnel_id = ask_id = 0;
    has_filters = false;
    uid_confirmed = 0;
    fc_node = 0;
    tunnel_sent_ms = 0;
    flush();

    uint8_t uid[DC_UNIQUE_ID_LEN];
    dronecan_uid(uid);
    random = uid[0] | (uid[1] << 8) | (uid[4] << 16); // two receivers shall not ask at the same times
    ask_again_in(UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_MIN_REQUEST_PERIOD_MS);

    open_bus(serial_port == RX_SERIAL_PORT_CANFD);
    canardInit(&canard, pool, sizeof(pool), dronecan_received, dronecan_wants, nullptr);
    if (serial_on) canardSetLocalNodeID(&canard, RX_DRONECAN_PREFERRED_NODE_ID);

    set_filters();
    dc_hal_enable_isr();
    dc_hal_start();
}


void tRxDroneCan::Listen(void) { dc_hal_rx_flush(); }


// what this node wants of the bus: the allocator's answers until it has a number, then questions of who it is, and the
// tunnel
void tRxDroneCan::set_filters(void)
{
    tDcHalAcceptanceFilterConfiguration filter[2];
    uint8_t num = 1;

    filter[0].rx_fifo = DC_HAL_RX_FIFO0;
    if (!has_id()) {
        filter[0].id = DC_MESSAGE_TYPE_TO_CAN_ID(UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID) | DC_SERVICE_NOT_MESSAGE_TO_CAN_ID(0);
        filter[0].mask = DC_MESSAGE_TYPE_MASK | DC_SERVICE_NOT_MESSAGE_MASK;
    } else {
        filter[0].id = DC_SERVICE_TYPE_TO_CAN_ID(UAVCAN_PROTOCOL_GETNODEINFO_REQUEST_ID) | DC_REQUEST_NOT_RESPONSE_TO_CAN_ID(1) |
                       DC_DESTINATION_ID_TO_CAN_ID(canardGetLocalNodeID(&canard)) | DC_SERVICE_NOT_MESSAGE_TO_CAN_ID(1);
        filter[0].mask = DC_SERVICE_TYPE_MASK | DC_REQUEST_NOT_RESPONSE_MASK | DC_DESTINATION_ID_MASK | DC_SERVICE_NOT_MESSAGE_MASK;
        if (serial_on) {
            filter[1].rx_fifo = DC_HAL_RX_FIFO1;
            filter[1].id = DC_MESSAGE_TYPE_TO_CAN_ID(UAVCAN_TUNNEL_TARGETTED_ID) | DC_SERVICE_NOT_MESSAGE_TO_CAN_ID(0);
            filter[1].mask = DC_MESSAGE_TYPE_MASK | DC_SERVICE_NOT_MESSAGE_MASK;
            num = 2;
        }
        has_filters = true;
    }
    dc_hal_config_acceptance_filters(filter, num);
}


void tRxDroneCan::Tick_ms(void)
{
    uint64_t now_us = micros64(); // each tick, or it misses the 32 bits' overflow
    uint32_t now_ms = millis32();

    if (!has_id()) {
        if ((int32_t)(now_ms - ask_at_ms) >= 0) ask_for_id();
        return;
    }
    if (!has_filters) set_filters();

    if (!fc_node) {
        to_fc.Flush(); // nobody to send it to
    } else
    if (!canardPeekTxQueue(&canard) && (to_fc.Available() || now_ms - tunnel_sent_ms > DRONECAN_TUNNEL_MS)) {
        tunnel_sent_ms = now_ms;
        send_tunnel();
    }

    DECc(tick_1hz, SYSTICK_DELAY_MS(1000));
    if (!tick_1hz) {
        canardCleanupStaleTransfers(&canard, now_us); // of messages which were never completed
        send_status();
    }
}


// a frame in and one out each time, so that the main loop does not wait for the bus
void tRxDroneCan::Do(void)
{
    CanardCANFrame frame;
    if (dc_hal_receive(&frame) > 0) canardHandleRxFrame(&canard, &frame, micros64());

    const CanardCANFrame* out = canardPeekTxQueue(&canard);
    if (out && dc_hal_transmit(out, millis32())) canardPopTxQueue(&canard); // 0: there is no room, later
}


void tRxDroneCan::broadcast(uint64_t signature, uint16_t type, uint8_t* const id, uint8_t priority, uint16_t len)
{
    canardBroadcast(&canard, signature, type, id, priority, buf, len, dc_hal_is_canfd());
}


bool tRxDroneCan::Wants(uint16_t type, CanardTransferType transfer, uint64_t* const signature)
{
    if (transfer == CanardTransferTypeRequest && type == UAVCAN_PROTOCOL_GETNODEINFO_ID) {
        *signature = UAVCAN_PROTOCOL_GETNODEINFO_REQUEST_SIGNATURE;
        return has_id();
    }
    if (transfer != CanardTransferTypeBroadcast) return false;
    switch (type) {
    case UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID:
        *signature = UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_SIGNATURE;
        return !has_id();
    case UAVCAN_TUNNEL_TARGETTED_ID:
        *signature = UAVCAN_TUNNEL_TARGETTED_SIGNATURE;
        return has_id() && serial_on;
    }
    return false;
}


void tRxDroneCan::Received(CanardRxTransfer* const transfer) // one of those Wants() wants
{
    if (transfer->transfer_type == CanardTransferTypeRequest) { // a question and a message can have the same number
        send_info(transfer);
    } else
    if (transfer->data_type_id == UAVCAN_TUNNEL_TARGETTED_ID) {
        tunnel_message(transfer);
    } else {
        id_answer(transfer);
    }
}


//-------------------------------------------------------
// Who this node is
//-------------------------------------------------------

void tRxDroneCan::send_status(void)
{
    memset(&msg.status, 0, sizeof(msg.status));
    msg.status.uptime_sec = millis32() / 1000;
    msg.status.health = UAVCAN_PROTOCOL_NODESTATUS_HEALTH_OK;
    msg.status.mode = UAVCAN_PROTOCOL_NODESTATUS_MODE_OPERATIONAL;
    uint16_t len = uavcan_protocol_NodeStatus_encode(&msg.status, buf, !dc_hal_is_canfd());
    broadcast(UAVCAN_PROTOCOL_NODESTATUS_SIGNATURE, UAVCAN_PROTOCOL_NODESTATUS_ID, &status_id, CANARD_TRANSFER_PRIORITY_LOW, len);
}


void tRxDroneCan::send_info(CanardRxTransfer* const transfer)
{
    memset(&msg.info, 0, sizeof(msg.info)); // the lengths in it too: another message was there
    msg.info.status.uptime_sec = millis32() / 1000;
    msg.info.status.health = UAVCAN_PROTOCOL_NODESTATUS_HEALTH_OK;
    msg.info.status.mode = UAVCAN_PROTOCOL_NODESTATUS_MODE_OPERATIONAL;
    msg.info.software_version.major = VERSION / 10000;
    msg.info.software_version.minor = (VERSION / 100) % 100;
    msg.info.software_version.optional_field_flags = 0;
    dronecan_uid(msg.info.hardware_version.unique_id);

    char* name = (char*)msg.info.name.data;
    strcpy(name, "tetherlrs." DEVICE_NAME); // 80 characters fit, no device's name comes near
    for (char* c = name; *c; c++) {
        if (*c == ' ') *c = '_';
        if (*c >= 'A' && *c <= 'Z') *c += 'a' - 'A';
    }
    msg.info.name.len = strlen(name);

    uint16_t len = uavcan_protocol_GetNodeInfoResponse_encode(&msg.info, buf, !dc_hal_is_canfd());
    canardRequestOrRespond(&canard, transfer->source_node_id, UAVCAN_PROTOCOL_GETNODEINFO_SIGNATURE, UAVCAN_PROTOCOL_GETNODEINFO_ID,
                           &transfer->transfer_id, transfer->priority, CanardResponse, buf, len, dc_hal_is_canfd());
}


//-------------------------------------------------------
// A number of its own
//-------------------------------------------------------
// The node sends the first 6 bytes of its unique id; the allocator repeats them, the node sends 6 more, then the last 4,
// and the answer to those has the number. Random times keep the nodes apart.

void tRxDroneCan::ask_again_in(uint32_t ms)
{
    random = 1664525 * random + 1013904223;
    ask_at_ms = millis32() + ms + (random >> 16) % UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_MAX_FOLLOWUP_DELAY_MS;
}


void tRxDroneCan::ask_for_id(void)
{
    uint8_t uid[DC_UNIQUE_ID_LEN];
    uint8_t ask[1 + UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_MAX_LENGTH_OF_UNIQUE_ID_IN_REQUEST];

    uint8_t len = DC_UNIQUE_ID_LEN - uid_confirmed;
    if (len > sizeof(ask) - 1) len = sizeof(ask) - 1;
    dronecan_uid(uid);
    ask[0] = (RX_DRONECAN_PREFERRED_NODE_ID << 1) | ((uid_confirmed) ? 0 : 1); // the number it would like, and: the first part
    memcpy(ask + 1, uid + uid_confirmed, len);
    canardBroadcast(&canard, UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_SIGNATURE, UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID,
                    &ask_id, CANARD_TRANSFER_PRIORITY_LOW, ask, 1 + len, false); // classic frames also on a CAN FD bus

    uid_confirmed = 0; // without an answer it starts over
    ask_again_in(UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_MIN_REQUEST_PERIOD_MS);
}


void tRxDroneCan::id_answer(CanardRxTransfer* const transfer)
{
    uid_confirmed = 0;
    ask_again_in(UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_MIN_REQUEST_PERIOD_MS);
    if (transfer->source_node_id == CANARD_BROADCAST_NODE_ID) return; // another node asks

    struct uavcan_protocol_dynamic_node_id_Allocation answer;
    if (uavcan_protocol_dynamic_node_id_Allocation_decode(transfer, &answer)) return;
    uint8_t uid[DC_UNIQUE_ID_LEN];
    dronecan_uid(uid);
    if (answer.unique_id.len > DC_UNIQUE_ID_LEN || memcmp(answer.unique_id.data, uid, answer.unique_id.len)) return; // for another

    if (answer.unique_id.len == DC_UNIQUE_ID_LEN) {
        canardSetLocalNodeID(&canard, answer.node_id);
    } else {
        uid_confirmed = answer.unique_id.len;
        ask_again_in(0);
    }
}


//-------------------------------------------------------
// The tunnel
//-------------------------------------------------------

void tRxDroneCan::tunnel_message(CanardRxTransfer* const transfer)
{
    if (!transfer->source_node_id || uavcan_tunnel_Targetted_decode(transfer, &msg.tunnel)) return;
    if (msg.tunnel.target_node != canardGetLocalNodeID(&canard) || msg.tunnel.serial_id != 0) return;

    // ArduPilot up to 4.5 leaves it undefined, whatever it sends
    uint8_t protocol = msg.tunnel.protocol.protocol;
    if (protocol != UAVCAN_TUNNEL_PROTOCOL_UNDEFINED) {
        if (SERIAL_LINK_MODE_IS_MAVLINK(Setup.Rx.SerialLinkMode) && protocol != UAVCAN_TUNNEL_PROTOCOL_MAVLINK2) return;
        if (SERIAL_LINK_MODE_IS_MSP(Setup.Rx.SerialLinkMode)) return;
    }

    fc_node = transfer->source_node_id;
    if (from_fc.HasSpace(msg.tunnel.buffer.len)) from_fc.PutBuf(msg.tunnel.buffer.data, msg.tunnel.buffer.len); // whole or not at all
}


void tRxDroneCan::send_tunnel(void)
{
    memset(&msg.tunnel, 0, sizeof(msg.tunnel));
    msg.tunnel.target_node = fc_node;
    msg.tunnel.protocol.protocol = (SERIAL_LINK_MODE_IS_MAVLINK(Setup.Rx.SerialLinkMode)) ? UAVCAN_TUNNEL_PROTOCOL_MAVLINK2 : UAVCAN_TUNNEL_PROTOCOL_UNDEFINED;
    msg.tunnel.options = UAVCAN_TUNNEL_TARGETTED_OPTION_LOCK_PORT;
    msg.tunnel.baudrate = Config.SerialBaudrate; // ArduPilot does not use it
    msg.tunnel.buffer.len = to_fc.GetBuf(msg.tunnel.buffer.data, DRONECAN_TUNNEL_MAX);
    uint16_t len = uavcan_tunnel_Targetted_encode(&msg.tunnel, buf, !dc_hal_is_canfd());
    broadcast(UAVCAN_TUNNEL_TARGETTED_SIGNATURE, UAVCAN_TUNNEL_TARGETTED_ID, &tunnel_id, CANARD_TRANSFER_PRIORITY_MEDIUM, len);
}


#else

class tRxDroneCan
{
  public:
    void Begin(uint8_t serial_port) {}
    void Listen(void) {}
    void Tick_ms(void) {}
    void Do(void) {}
};

tRxDroneCan dronecan;

#endif // USE_DRONECAN

#endif // DRONECAN_PORT_H
