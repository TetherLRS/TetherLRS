//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Host test of the receiver's CAN port (src/rx/dronecan_port.h) with the real libcanard, on a bus which takes the time a
// real one does, against an autopilot which opens the tunnel and gives out node ids as ArduPilot does.
// Run with test/run_tests.sh; the messages' code has to be there, see "needs".
// needs: ../src/common/dronecan/out/src
// build: -Isim/fake -DFD=0 -x c ../src/modules/stm32-dronecan-lib/libcanard/canard.c ../src/common/dronecan/out/src/*.c -x c++
// build: -Isim/fake -DFD=1 -x c ../src/modules/stm32-dronecan-lib/libcanard/canard.c ../src/common/dronecan/out/src/*.c -x c++
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <string>
#include <vector>


static int failures;
static void check(const char* what, bool ok) { printf("  %-4s %s\n", ok ? "ok" : "FAIL", what); if (!ok) failures++; }

static uint64_t now_us;
volatile uint32_t millis32(void) { return now_us / 1000; }
uint64_t micros64(void) { return now_us; }


//-- what the port takes from the rest of the firmware

#define USE_DRONECAN
#define DEVICE_NAME  "MATEK mR24-30C"
#define VERSION  20000
#define FDCAN_IRQ_PRIORITY  14
#define ALIGNED8_ATTR  __attribute__((aligned(8)))
#define RX_DRONECAN_PREFERRED_NODE_ID  68
#define RX_SERIAL_RXBUFSIZE  2048
#define RX_SERIAL_TXBUFSIZE  1024
#define SYSTICK_DELAY_MS(x)  (x)
#define DECc(tick, period)  if (tick) { tick--; } else { tick = (period) - 1; }

enum { RX_SERIAL_PORT_SERIAL = 0, RX_SERIAL_PORT_CAN, RX_SERIAL_PORT_CANFD };
#define RX_SERIAL_PORT_IS_CAN(x)  ((x) == RX_SERIAL_PORT_CAN || (x) == RX_SERIAL_PORT_CANFD)
enum { SERIAL_LINK_MODE_TRANSPARENT = 0, SERIAL_LINK_MODE_MAVLINK, SERIAL_LINK_MODE_MSP_X };
#define SERIAL_LINK_MODE_IS_MAVLINK(x)  ((x) == SERIAL_LINK_MODE_MAVLINK)
#define SERIAL_LINK_MODE_IS_MSP(x)  ((x) == SERIAL_LINK_MODE_MSP_X)

struct tSetup { struct { uint8_t SerialLinkMode; } Rx; } Setup;
struct tGlobalConfig { uint32_t SerialBaudrate; } Config;

class tSerialBase
{
  public:
    virtual bool full(void) { return false; }
    virtual void putbuf(uint8_t* const buf, uint16_t len) {}
    virtual uint16_t tx_room(void) { return UINT16_MAX; }
    virtual bool available(void) { return false; }
    virtual char getc(void) { return '\0'; }
    virtual uint16_t getbuf(uint8_t* const buf, uint16_t len_max) { return 0; }
    virtual void flush(void) {}
    virtual uint16_t bytes_available(void) { return 0; }
};

static uint32_t mcu_cpu_id(void) { return 0x20036468; }
static void mcu_uid(uint8_t uid[12]) { for (uint8_t i = 0; i < 12; i++) uid[i] = 0xA0 + i; }

enum { IO_PA11, IO_PA12, IO_MODE_OUTPUT_ALTERNATE_PP, IO_AF_9, IO_SPEED_VERYFAST };
static void gpio_init_af(int, int, int, int) {}
#define LL_RCC_SetFDCANClockSource(x)
#define LL_RCC_PLL_EnableDomain_48M()
#define LL_APB1_GRP1_EnableClock(x)
#define HAL_RCCEx_GetPeriphCLKFreq(x)  80000000

#include "../src/modules/stm32-dronecan-lib/stm32-dronecan-driver.h"


//-- the bus: one frame at a time, the one with the lowest id first; each end has three places to send from, as an FDCAN

struct tFrame { CanardCANFrame f; int from; };
static std::deque<CanardCANFrame> tx_fifo[3]; // 0: the receiver, 1: the autopilot, 2: another node
static std::deque<CanardCANFrame> rx_buf; // of the receiver
static uint64_t bus_free_us;
static uint32_t lost_frames;
static bool bus_fd, fd_seen, bus_dead;
static std::vector<tDcHalAcceptanceFilterConfiguration> filters;
static uint64_t other_asks_us; // another node without a number, which waits as the protocol wants it but never goes on

static uint32_t frame_us(const CanardCANFrame& f) // with about a tenth of stuff bits
{
    if (!f.canfd) return (67 + 8 * f.data_len) * 11 / 10;
    return 35 + (40 + 8 * f.data_len) * 11 / 10 / 4;
}

static void autopilot_frame(const CanardCANFrame& f);

static void bus_do(void)
{
    if (bus_dead) { tx_fifo[0].clear(); return; } // nobody acknowledges: the driver drops them
    if (now_us < bus_free_us) return;
    int first = -1;
    for (int n = 0; n < 3; n++) {
        if (tx_fifo[n].empty()) continue;
        if (first < 0 || (tx_fifo[n].front().id & CANARD_CAN_EXT_ID_MASK) < (tx_fifo[first].front().id & CANARD_CAN_EXT_ID_MASK)) first = n;
    }
    if (first < 0) return;
    CanardCANFrame f = tx_fifo[first].front();
    tx_fifo[first].pop_front();
    bus_free_us = now_us + frame_us(f);
    if ((f.id & 0x3FF80) == (1u << 8)) other_asks_us = now_us + 600000 + rand() % 400000;
    if (first == 0) { autopilot_frame(f); return; }
    if (first == 2) autopilot_frame(f);
    for (auto& flt : filters) {
        if (((f.id ^ flt.id) & flt.mask & CANARD_CAN_EXT_ID_MASK) == 0) {
            if (f.canfd) fd_seen = true;
            if (rx_buf.size() >= DRONECAN_RXFRAMEBUFSIZE - 1) lost_frames++; else rx_buf.push_back(f);
            return;
        }
    }
}

int16_t dc_hal_init(DC_HAL_CAN_ENUM, const tDcHalCanTimings* const, const tDcHalCanDataTimings* const data, const DC_HAL_IFACE_MODE_ENUM)
{
    bus_fd = data;
    fd_seen = false;
    rx_buf.clear();
    tx_fifo[0].clear();
    return 0;
}
int16_t dc_hal_start(void) { return 0; }
uint8_t dc_hal_is_canfd(void) { return fd_seen; }
int16_t dc_hal_transmit(const CanardCANFrame* const frame, uint32_t)
{
    if (tx_fifo[0].size() >= 3) return 0;
    tx_fifo[0].push_back(*frame);
    return 1;
}
int16_t dc_hal_receive(CanardCANFrame* const frame)
{
    if (rx_buf.empty()) return 0;
    *frame = rx_buf.front();
    rx_buf.pop_front();
    return 1;
}
int16_t dc_hal_config_acceptance_filters(const tDcHalAcceptanceFilterConfiguration* const f, const uint8_t num) { filters.assign(f, f + num); return 0; }
int16_t dc_hal_enable_isr(void) { return 0; }
void dc_hal_rx_flush(void) { rx_buf.clear(); }
int16_t dc_hal_compute_timings(const uint32_t clock, const uint32_t, tDcHalCanTimings* const) { return (clock == 80000000) ? 0 : -1; }
int16_t dc_hal_compute_data_timings(const uint32_t clock, const uint32_t, tDcHalCanDataTimings* const) { return (clock == 80000000) ? 0 : -1; }


#define private public // its libcanard is looked into
#include "../src/rx/dronecan_port.h"
#undef private


//-- the autopilot, node 10

static struct {
    CanardInstance canard;
    uint8_t pool[32768] __attribute__((aligned(8)));
    bool tunnel, allocates;
    uint8_t tunnel_id, info_id, alloc_id;
    std::string got; // from the receiver's tunnel
    uint32_t got_messages, got_empty, statuses, infos, bad_answers;
    uint8_t status_node, info_node, last_len, protocol;
    std::string name;
    uint8_t info_uid[16];
    std::string uid; // of the node asking for a number
    uint8_t gives, wanted;
    uint32_t allocations;
    uint8_t target, serial_id, says;
} fc;

static bool fc_wants(const CanardInstance*, uint64_t* sig, uint16_t type, CanardTransferType t, uint8_t)
{
    if (t == CanardTransferTypeResponse && type == UAVCAN_PROTOCOL_GETNODEINFO_ID) { *sig = UAVCAN_PROTOCOL_GETNODEINFO_SIGNATURE; return true; }
    if (t != CanardTransferTypeBroadcast) return false;
    switch (type) {
    case UAVCAN_PROTOCOL_NODESTATUS_ID: *sig = UAVCAN_PROTOCOL_NODESTATUS_SIGNATURE; return true;
    case UAVCAN_TUNNEL_TARGETTED_ID: *sig = UAVCAN_TUNNEL_TARGETTED_SIGNATURE; return true;
    case UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID: *sig = UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_SIGNATURE; return true;
    }
    return false;
}

static void fc_got(CanardInstance*, CanardRxTransfer* t)
{
    if (t->transfer_type == CanardTransferTypeResponse) {
        static uavcan_protocol_GetNodeInfoResponse info;
        if (uavcan_protocol_GetNodeInfoResponse_decode(t, &info)) { fc.bad_answers++; return; }
        fc.infos++;
        fc.info_node = t->source_node_id;
        fc.name = std::string((char*)info.name.data, info.name.len);
        memcpy(fc.info_uid, info.hardware_version.unique_id, 16);
    } else
    if (t->data_type_id == UAVCAN_PROTOCOL_NODESTATUS_ID) {
        fc.statuses++;
        fc.status_node = t->source_node_id;
    } else
    if (t->data_type_id == UAVCAN_TUNNEL_TARGETTED_ID) {
        static uavcan_tunnel_Targetted m;
        if (uavcan_tunnel_Targetted_decode(t, &m) || m.target_node != 10) { fc.bad_answers++; return; }
        fc.got_messages++;
        fc.protocol = m.protocol.protocol;
        if (!m.buffer.len) fc.got_empty++;
        fc.last_len = m.buffer.len;
        fc.got.append((char*)m.buffer.data, m.buffer.len);
    } else
    if (fc.allocates && t->source_node_id == 0) { // as AP_DroneCAN_DNA_Server
        uavcan_protocol_dynamic_node_id_Allocation a;
        if (uavcan_protocol_dynamic_node_id_Allocation_decode(t, &a)) { fc.bad_answers++; return; }
        if (a.first_part_of_unique_id) { fc.uid = ""; fc.wanted = a.node_id; } else if (fc.uid.empty()) return;
        fc.uid.append((char*)a.unique_id.data, a.unique_id.len);
        if (fc.uid.size() > 16) { fc.uid = ""; return; }
        uavcan_protocol_dynamic_node_id_Allocation r = {};
        r.unique_id.len = fc.uid.size();
        memcpy(r.unique_id.data, fc.uid.data(), fc.uid.size());
        if (fc.uid.size() == 16) { r.node_id = fc.gives; fc.allocations++; fc.uid = ""; }
        uint8_t b[32];
        uint32_t len = uavcan_protocol_dynamic_node_id_Allocation_encode(&r, b, true);
        canardBroadcast(&fc.canard, UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_SIGNATURE, UAVCAN_PROTOCOL_DYNAMIC_NODE_ID_ALLOCATION_ID, &fc.alloc_id, CANARD_TRANSFER_PRIORITY_LOW, b, len, false);
    }
}

static void autopilot_frame(const CanardCANFrame& f) { canardHandleRxFrame(&fc.canard, &f, now_us); }

static void fc_ask_info(uint8_t node)
{
    canardRequestOrRespond(&fc.canard, node, UAVCAN_PROTOCOL_GETNODEINFO_SIGNATURE, UAVCAN_PROTOCOL_GETNODEINFO_ID, &fc.info_id, CANARD_TRANSFER_PRIORITY_LOW, CanardRequest, "", 0, FD);
}

static void fc_send(const std::string& data)
{
    static uavcan_tunnel_Targetted m;
    uint8_t b[256];
    m = {};
    m.target_node = fc.target;
    m.serial_id = fc.serial_id;
    m.protocol.protocol = fc.says;
    m.buffer.len = data.size();
    memcpy(m.buffer.data, data.data(), data.size());
    uint32_t len = uavcan_tunnel_Targetted_encode(&m, b, !FD);
    canardBroadcast(&fc.canard, UAVCAN_TUNNEL_TARGETTED_SIGNATURE, UAVCAN_TUNNEL_TARGETTED_ID, &fc.tunnel_id, CANARD_TRANSFER_PRIORITY_MEDIUM, b, len, FD);
}

static void fc_do(void)
{
    const CanardCANFrame* f = canardPeekTxQueue(&fc.canard);
    if (f && tx_fifo[1].size() < 3) { tx_fifo[1].push_back(*f); canardPopTxQueue(&fc.canard); }
}


//-- both run

static uint16_t peak; // blocks of the receiver's libcanard
static std::string from_port; // what the receiver's serial code has read
static bool reads = true;
static uint32_t loop_us = 30;
extern "C" { CanardPoolAllocatorStatistics canardGetPoolAllocatorStatistics(CanardInstance* ins); }

static void run_ms(uint32_t ms)
{
    uint64_t end = now_us + ms * 1000ull;
    static uint64_t next_ms;
    if (next_ms < now_us) next_ms = now_us;
    while (now_us < end) {
        now_us += 10;
        bus_do();
        fc_do();
        if (now_us >= next_ms) { next_ms += 1000; dronecan.Tick_ms(); }
        if (now_us % loop_us < 10) {
            dronecan.Do();
            uint8_t b[64];
            uint16_t len;
            while (reads && (len = dronecan.getbuf(b, sizeof(b)))) from_port.append((char*)b, len);
        }
    }
}

static void start(uint8_t port)
{
    now_us += 1000000;
    tx_fifo[1].clear();
    tx_fifo[2].clear();
    bus_dead = false;
    memset((void*)&fc.canard, 0, sizeof(fc.canard));
    fc.got = ""; fc.uid = ""; fc.name = "";
    fc.got_messages = fc.got_empty = fc.statuses = fc.infos = fc.bad_answers = fc.allocations = 0;
    fc.status_node = 0;
    fc.target = 68; fc.serial_id = 0; fc.says = UAVCAN_TUNNEL_PROTOCOL_UNDEFINED;
    fc.allocates = true; fc.gives = 125;
    canardInit(&fc.canard, fc.pool, sizeof(fc.pool), fc_got, fc_wants, nullptr);
    canardSetLocalNodeID(&fc.canard, 10);
    from_port = "";
    reads = true;
    lost_frames = 0;
    dronecan.Begin(port);
    dronecan.Listen();
}

static std::string noise(size_t len)
{
    std::string s;
    while (s.size() < len) s += (char)rand();
    return s;
}

static void put(const std::string& s) { dronecan.putbuf((uint8_t*)s.data(), s.size()); }


int main()
{
    const uint8_t port = FD ? RX_SERIAL_PORT_CANFD : RX_SERIAL_PORT_CAN;
    Config.SerialBaudrate = 115200;

    printf("the node on the bus\n");
    start(port);
    run_ms(3500);
    check("it is node 68, and says once a second that it is there", fc.status_node == 68 && fc.statuses >= 3 && fc.statuses <= 4);
    check("without a number having been asked for", fc.allocations == 0 && dronecan.serial_on);
    fc_ask_info(68);
    run_ms(20);
    check("it says who it is", fc.infos == 1 && fc.info_node == 68 && fc.name == "tetherlrs.matek_mr24-30c");
    uint8_t uid[16];
    dronecan_uid(uid);
    check("and its unique id", !memcmp(fc.info_uid, uid, 16));

    printf("the tunnel\n");
    std::string s = noise(300);
    put(s);
    run_ms(100);
    check("nothing goes out before the autopilot has opened it", fc.got_messages == 0 && dronecan.tx_room() == RX_SERIAL_TXBUFSIZE - 1);
    s = noise(50);
    fc_send(s);
    run_ms(20);
    check("the autopilot's data comes", from_port == s);
    check("and it is answered at once, with an empty message", fc.got_messages == 1 && fc.got_empty == 1);
    run_ms(2100);
    check("an empty message each half a second", fc.got_empty == 5 && fc.got_messages == 5);

    s = noise(1);
    put(s);
    uint64_t t0 = now_us;
    while (fc.got != s && now_us - t0 < 50000) run_ms(1);
    printf("  a byte takes %u ms\n", (unsigned)((now_us - t0) / 1000));
    check("a byte goes within 2 ms", now_us - t0 <= 2000);

    fc.got = "";
    s = noise(1023);
    put(s);
    check("the queue is full, and says so", dronecan.tx_room() == 0 && dronecan.full());
    t0 = now_us;
    while (fc.got.size() < s.size() && now_us - t0 < 200000) run_ms(1);
    printf("  1023 bytes take %u ms\n", (unsigned)((now_us - t0) / 1000));
    check("1023 bytes at once arrive whole", fc.got == s);
    check("in messages of up to 120 bytes", fc.last_len == 1023 % 120);

    printf("both ways at once\n");
    fc.got = ""; from_port = "";
    std::string up, down;
    peak = 0;
    t0 = now_us;
    for (int i = 0; i < 2000; i++) {
        uint16_t len = rand() % 60; // about 30 kB/s, more than the fastest link
        if (len <= dronecan.tx_room()) { std::string m = noise(len); put(m); up += m; }
        if (i % 12 == 0) { std::string m = noise(120); fc_send(m); down += m; } // 10 kB/s
        run_ms(1);
    }
    run_ms(200);
    printf("  %u bytes/s out, %u bytes/s in\n", (unsigned)(up.size() / 2), (unsigned)(down.size() / 2));
    check("out: whole and in order", fc.got == up && up.size() > (FD ? 55000u : 45000u));
    check("in: whole and in order", from_port == down && !lost_frames);
    CanardPoolAllocatorStatistics stats = canardGetPoolAllocatorStatistics(&dronecan.canard);
    printf("  libcanard's memory: %u blocks of %u at most\n", stats.peak_usage_blocks, stats.capacity_blocks);
    check("libcanard has a quarter of its memory left", stats.peak_usage_blocks * 4 <= stats.capacity_blocks * 3);

    from_port = "";
    reads = false;
    down = "";
    for (int i = 0; i < 40; i++) { std::string m = noise(120); fc_send(m); down += m; run_ms(5); }
    reads = true;
    run_ms(5);
    check("a queue nobody reads keeps whole messages", from_port == down.substr(0, 2047 / 120 * 120));

    printf("what is not for it\n");
    from_port = "";
    fc.target = 69; fc_send(noise(20)); run_ms(10);
    fc.target = 68; fc.serial_id = 1; fc_send(noise(20)); run_ms(10);
    check("another node's, another port's", from_port == "");
    fc.serial_id = 0;
    Setup.Rx.SerialLinkMode = SERIAL_LINK_MODE_MAVLINK;
    fc.says = UAVCAN_TUNNEL_PROTOCOL_GPS_GENERIC; fc_send(noise(20)); run_ms(10);
    check("in MAVLink mode another protocol", from_port == "");
    fc.says = UAVCAN_TUNNEL_PROTOCOL_MAVLINK2; fc_send("abc"); run_ms(10);
    put("d");
    run_ms(10);
    check("but MAVLink it is", from_port == "abc" && fc.protocol == UAVCAN_TUNNEL_PROTOCOL_MAVLINK2);
    Setup.Rx.SerialLinkMode = SERIAL_LINK_MODE_TRANSPARENT;

    printf("a bus with nobody on it\n");
    bus_dead = true;
    for (int i = 0; i < 200; i++) { std::string m = noise(30); if (m.size() <= dronecan.tx_room()) put(m); run_ms(10); }
    bus_dead = false;
    run_ms(100);
    fc.got = ""; from_port = "";
    s = noise(400); put(s);
    std::string s2 = noise(100); fc_send(s2);
    run_ms(100);
    check("afterwards it goes on", fc.got == s && from_port == s2);

    printf("a number from the autopilot\n");
    int most_ms = 0;
    bool all = true;
    for (int i = 0; i < 40; i++) {
        start(RX_SERIAL_PORT_SERIAL);
        now_us += rand() % 1000;
        fc.gives = 100 + i % 20;
        int ms = 0;
        while (!fc.allocations && ms < 10000) { run_ms(10); ms += 10; }
        run_ms(1100);
        if (ms > most_ms) most_ms = ms;
        if (fc.allocations != 1 || fc.status_node != fc.gives) all = false;
        fc_ask_info(fc.gives);
        run_ms(20);
        if (fc.infos != 1 || fc.bad_answers) all = false;
        fc.target = fc.gives;
        fc_send(noise(20));
        run_ms(20);
        if (from_port != "" || fc.got_messages) all = false; // its serial data goes elsewhere
    }
    printf("  after %d ms at most\n", most_ms);
    check("it gets it, uses it, and has no tunnel", all);
    check("within two seconds", most_ms <= 2000);
    check("it asks for 68", fc.wanted == 68 && !dronecan.serial_on);

    all = true;
    most_ms = 0;
    for (int i = 0; i < 40; i++) {
        start(RX_SERIAL_PORT_SERIAL);
        other_asks_us = now_us + rand() % 500000;
        int ms = 0;
        while (!fc.allocations && ms < 20000) {
            if (now_us >= other_asks_us) {
                CanardCANFrame f = {};
                uint8_t d[7] = { 1, 9, 8, 7, 6, 5, 4 };
                f.id = CANARD_CAN_FRAME_EFF | (24u << 24) | ((uint32_t)(rand() & 0x3FFF) << 10) | (1u << 8);
                memcpy(f.data, d, 7);
                f.data[7] = 0xC0 | (rand() & 0x1F);
                f.data_len = 8;
                tx_fifo[2].push_back(f);
            }
            run_ms(10);
            ms += 10;
        }
        if (ms > most_ms) most_ms = ms;
        run_ms(1100);
        if (fc.allocations != 1 || fc.status_node != 125) all = false;
    }
    printf("  after %d ms at most\n", most_ms);
    check("also while another node asks", all);

    // the autopilot is switched on later
    start(RX_SERIAL_PORT_SERIAL);
    bus_dead = true;
    run_ms(60000);
    check("a minute alone fills no memory", canardGetPoolAllocatorStatistics(&dronecan.canard).current_usage_blocks <= 1);
    bus_dead = false;
    run_ms(4000);
    check("and then it gets its number", fc.status_node == 125);

    printf(failures ? "\n%d FAILED\n" : "\nall ok\n", failures);
    return failures ? 1 : 0;
}
