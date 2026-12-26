//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Link simulation: the LR1121, as far as the firmware uses it. Part of node.cpp
//*******************************************************
// A command has two bytes. One that reads is answered in the next transaction, which begins with a status byte.

const uint32_t CHIP_SENT = LR11XX_IRQ_TX_DONE, CHIP_HEARD = LR11XX_IRQ_RX_DONE, CHIP_TIMEOUT = LR11XX_IRQ_TIMEOUT;

#define TX_START_US  215


static void chip_wakes(tChip* c) {}

static uint32_t chip_u32(const uint8_t* d) { return (uint32_t)d[0] << 24 | d[1] << 16 | d[2] << 8 | d[3]; }


// what comes out of the board's amplifier, as lr11xx_rfpower_calc() has it
static float chip_dbm(const tChip* c)
{
    static const int8_t at[][2] = { { -18, 3 }, { -11, 10 }, { -6, 14 }, { 2, 20 } };
    int8_t power = c->power;
    if (c->pa != LR11XX_PA_SELECT_HF_PA) return power - 2;
    for (int i = 3; i > 0; i--) if (power >= at[i][0]) return at[i][1];
    return at[0][1];
}


static void chip_says(tChip* c, std::initializer_list<uint8_t> what)
{
    c->said[0] = 0x04; // status 1: the command was fine
    c->said_len = 1;
    for (uint8_t b : what) c->said[c->said_len++] = b;
}


static void chip_command(int r)
{
    tChip* c = &chip[r];
    if (c->said_len) { c->said_len = 0; return; } // that was the answer
    uint16_t op = (c->cmd[0] << 8) | c->cmd[1];
    const uint8_t* d = &c->cmd[2];
    int num = c->num - 2;
    int busy_ns = 1000;
    bool is_2p4 = (c->hz > 1e9);
    bool is_lora = (c->packet_type == LR11XX_PACKET_TYPE_LORA);

    if (!c->modulated && !op) return; // it started over just before it was asked for its answer
    if (!c->modulated && (op == LR11XX_CMD_SET_TX || op == LR11XX_CMD_SET_RX)) { c->busy_until = H->now + 60000; return; } // see the SX1280

    switch (op) {
    case LR11XX_CMD_SET_STANDBY: c->mode = CHIP_STANDBY; c->until = INT64_MAX; break;
    case LR11XX_CMD_SET_FS: c->mode = CHIP_FS; c->until = INT64_MAX; busy_ns = 50000; break;
    case LR11XX_CMD_SET_PACKET_TYPE:
        if (c->mode == CHIP_TX || c->mode == CHIP_RX) H->fail(H, "the packet type is for a chip that rests");
        c->packet_type = d[0];
        break;
    case LR11XX_CMD_SET_RF_FREQUENCY: c->hz = chip_u32(d); break;
    case LR11XX_CMD_SET_PA_CONFIG: c->pa = d[0]; break;
    case LR11XX_CMD_SET_TX_PARAMS: c->power = d[0]; break;
    case LR11XX_CMD_SET_PACKET_PARAMS:
        c->tx_len = (is_lora) ? d[3] : d[6];
        c->implicit = (is_lora && d[2] == LR11XX_LORA_HEADER_IMPLICIT);
        break;
    case LR11XX_CMD_SET_MODULATION_PARAMS:
        c->modulated = true;
        if (is_lora) {
            c->sf = d[0];
            c->bw_khz = (d[1] == LR11XX_LORA_BW_800) ? 812 : (d[1] == LR11XX_LORA_BW_500) ? 500 : (d[1] == LR11XX_LORA_BW_250) ? 250 : (d[1] == LR11XX_LORA_BW_125) ? 125 : 0;
            c->li = (d[2] == LR11XX_LORA_CR_LI_4_5);
            if (!c->bw_khz || (!c->li && d[2] != LR11XX_LORA_CR_4_5)) H->fail(H, "modulation the simulation does not know");
        } else {
            uint32_t rate = chip_u32(d);
            c->sf = (rate == 250000) ? SIM_FSK_250 : SIM_FSK_100;
            c->bw_khz = (rate == 250000) ? 500 : 250;
            if (rate != 250000 && rate != 100000) H->fail(H, "modulation the simulation does not know");
        }
        break;
    case LR11XX_CMD_SET_GFSK_SYNC_WORD: c->fsk_sync = (d[0] << 8) | d[1]; break;
    case LR11XX_CMD_SET_DIO_IRQ_PARAMS: c->dio_mask = c->irq_mask = chip_u32(d); break;
    case LR11XX_CMD_CLEAR_IRQ: c->irq &=~ chip_u32(d); break;
    case LR11XX_CMD_WRITE_BUFFER_8:
        for (int i = 0; i < num; i++) c->buf[(uint8_t)i] = d[i];
        break;

    case LR11XX_CMD_SET_TX: {
        if (!c->hz) H->fail(H, "it sends without a frequency");
        if ((c->pa == LR11XX_PA_SELECT_HF_PA) != is_2p4) H->fail(H, "the other band's amplifier");
        tSimFrame f;
        tModeRadio radio = { MODEM_LORA, c->sf, (uint16_t)((c->bw_khz == 812) ? 800 : c->bw_khz), 0 };
        uint16_t kbps = (c->sf == SIM_FSK_250) ? 250 : 100;
        uint32_t toa_us = (is_lora) ? lora_toa_us(&radio, c->li, c->tx_len) : fsk_toa_us(kbps, c->tx_len);
        int bits = 8 * c->tx_len - 1, group = 4 * c->sf; // the header has 20 more
        if (c->implicit) toa_us -= 5 * ((bits + 20) / group - bits / group) * ((1000UL << c->sf) / c->bw_khz);
        uint32_t tmo_us = ((d[0] << 16) | (d[1] << 8) | d[2]) * 1000000ULL / 32768;
        c->mode = CHIP_TX;
        c->tx_cut = (tmo_us && toa_us > tmo_us);
        c->until = H->now + (TX_START_US + ((c->tx_cut) ? tmo_us : toa_us)) * 1000LL;
        f.node = H->node;
        f.radio = r;
        f.t0 = H->now + TX_START_US * 1000LL;
        f.t1 = c->until;
        f.cut = 0;
        f.preamble = (is_lora) ? (LORA_PREAMBLE * 1000000LL << c->sf) / c->bw_khz : fsk_preamble_bits(kbps) * 1000000LL / kbps;
        f.hz = c->hz;
        f.bw_khz = c->bw_khz;
        f.sf = c->sf;
        f.sync = (is_lora) ? 0 : c->fsk_sync;
        f.fixed_len = (c->implicit) ? c->tx_len : 0;
        f.dbm = chip_dbm(c);
        f.len = c->tx_len;
        memcpy(f.data, c->buf, f.len);
        if (!c->tx_cut) H->air_send(H, &f);
        busy_ns = 60000;
        break; }

    case LR11XX_CMD_SET_RX:
        if (d[0] || d[1] || d[2]) H->fail(H, "a receive timeout, which the simulation does not have");
        c->mode = CHIP_RX;
        c->listen.since = H->now + 85000;
        c->listen.hz = c->hz;
        c->listen.bw_khz = c->bw_khz;
        c->listen.sf = c->sf;
        c->listen.fixed_len = (c->implicit) ? c->tx_len : 0;
        c->listen.sync = (is_lora) ? 0 : c->fsk_sync;
        chip_look(r);
        busy_ns = 85000;
        break;

    case LR11XX_CMD_GET_VERSION: chip_says(c, { 0x22, 0x03, 0x01, 0x03 }); break;
    case LR11XX_CMD_GET_PACKET_TYPE: chip_says(c, { c->packet_type }); break;
    case LR11XX_CMD_GET_RX_BUFFER_STATUS: chip_says(c, { c->heard.len, 0 }); break;
    case LR11XX_CMD_GET_RSSI_INT:
        chip_says(c, { (uint8_t)((c->mode == CHIP_RX) ? std::clamp(-2 * H->air_rssi(H, r, c->listen.hz), 0.0f, 255.0f) : 255) });
        break;
    case LR11XX_CMD_GET_PACKET_STATUS: {
        uint8_t rssi = std::clamp(-2 * (c->heard.rssi - ((is_lora && c->heard.snr < 0) ? c->heard.snr : 0)), 0.0f, 255.0f);
        uint8_t snr = (int8_t)std::clamp(4 * c->heard.snr, -120.0f, 50.0f);
        if (is_lora) chip_says(c, { rssi, snr, rssi }); else chip_says(c, { rssi, rssi, 0, 0 });
        break; }
    case LR11XX_CMD_READ_BUFFER_8:
        chip_says(c, {});
        for (int i = 0; i < d[1]; i++) c->said[c->said_len++] = c->buf[(uint8_t)(d[0] + i)];
        break;

    case LR11XX_CMD_CALIB_IMAGE: busy_ns = 3000000; break;
    case LR11XX_CMD_GET_STATUS:
    case LR11XX_CMD_SET_REG_MODE:
    case LR11XX_CMD_SET_RXTX_FALLBACK_MODE:
    case LR11XX_CMD_SET_RX_BOOSTED:
    case LR11XX_CMD_SET_DIO_AS_RF_SWITCH:
    case LR11XX_CMD_WRITE_REG_MEM_MASK_32:
        break;
    default:
        H->fail(H, "command the simulation does not know");
    }
    c->busy_until = H->now + busy_ns;
}


static uint8_t chip_answer(int r, int i)
{
    tChip* c = &chip[r];
    if (c->said_len) return (i < c->said_len) ? c->said[i] : 0;
    if (i >= 2 && i < 6 && ((c->cmd[0] << 8) | c->cmd[1]) == LR11XX_CMD_GET_STATUS) return c->irq >> (8 * (5 - i));
    return 0;
}
