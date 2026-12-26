//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// Link simulation: the SX1280, as far as the firmware uses it. Part of node.cpp
//*******************************************************

const uint32_t CHIP_SENT = SX1280_IRQ_TX_DONE, CHIP_HEARD = SX1280_IRQ_RX_DONE, CHIP_TIMEOUT = SX1280_IRQ_RX_TX_TIMEOUT;

#define TX_START_US  90 // from the command to the frame: the synthesizer locks and the PA ramps. Measured on boards, as the next one


static void chip_wakes(tChip* c)
{
    c->reg[SX1280_REG_FIRMWARE_VERSION_MSB] = 0xA9;
    c->reg[SX1280_REG_FIRMWARE_VERSION_MSB + 1] = 0xB5;
}


static uint32_t chip_sync(const tChip* c) // of FLRC
{
    const uint8_t* r = &c->reg[SX1280_REG_FLRC_SyncWordAddress1];
    return (SIM_IS_LORA(c->sf)) ? 0 : (uint32_t)r[0] << 24 | r[1] << 16 | r[2] << 8 | r[3];
}


static void chip_command(int r)
{
    tChip* c = &chip[r];
    const uint8_t* d = &c->cmd[1];
    int num = c->num - 1;
    int busy_ns = 1000;

    // started over by itself and set to nothing: it sends and hears what nobody here knows
    if (!c->modulated && (c->cmd[0] == SX1280_CMD_SET_TX || c->cmd[0] == SX1280_CMD_SET_RX)) { c->busy_until = H->now + 60000; return; }

    switch (c->cmd[0]) {
    case SX1280_CMD_SET_STANDBY: c->mode = CHIP_STANDBY; c->until = INT64_MAX; break;
    case SX1280_CMD_SET_FS: c->mode = CHIP_FS; c->until = INT64_MAX; busy_ns = 50000; break;
    case SX1280_CMD_SET_PACKET_TYPE: c->packet_type = d[0]; break;
    case SX1280_CMD_SET_RF_FREQUENCY: c->hz = ((d[0] << 16) | (d[1] << 8) | d[2]) * (52e6 / (1 << 18)); break;
    case SX1280_CMD_SET_TX_PARAMS: c->power = d[0]; break;
    case SX1280_CMD_SET_PACKET_PARAMS:
        c->tx_len = (c->packet_type == SX1280_PACKET_TYPE_LORA) ? d[2] : d[4];
        c->implicit = (c->packet_type == SX1280_PACKET_TYPE_LORA && d[1] == SX1280_LORA_HEADER_IMPLICIT);
        break;
    case SX1280_CMD_SET_MODULATION_PARAMS:
        c->modulated = true;
        c->sf = (c->packet_type == SX1280_PACKET_TYPE_LORA) ? d[0] >> 4 : (d[0] == SX1280_FLRC_BR_1_300_BW_1_2) ? SIM_FLRC_1300 : SIM_FLRC;
        if ((!SIM_IS_LORA(c->sf) && c->sf == SIM_FLRC && d[0] != SX1280_FLRC_BR_0_650_BW_0_6) ||
            d[1] != ((SIM_IS_LORA(c->sf)) ? SX1280_LORA_BW_800 : (c->sf == SIM_FLRC) ? SX1280_FLRC_CR_1_2 : SX1280_FLRC_CR_3_4)) H->fail(H, "modulation the simulation does not know");
        break;
    case SX1280_CMD_SET_DIOIRQ_PARAMS: c->irq_mask = (d[0] << 8) | d[1]; c->dio_mask = (d[2] << 8) | d[3]; break;
    case SX1280_CMD_CLR_IRQ_STATUS: c->irq &=~ ((d[0] << 8) | d[1]); break;
    case SX1280_CMD_WRITE_REGISTER:
        for (int i = 2; i < num; i++) c->reg[(((d[0] << 8) | d[1]) + i - 2) & 0xFFF] = d[i];
        break;
    case SX1280_CMD_WRITE_BUFFER:
        for (int i = 1; i < num; i++) c->buf[(uint8_t)(d[0] + i - 1)] = d[i];
        break;
    case SX1280_CMD_SET_BUFFER_BASEADDRESS:
        if (d[0] || d[1]) H->fail(H, "the simulation has the frames at the buffer's start");
        break;

    case SX1280_CMD_SET_TX: {
        tSimFrame f;
        tModeRadio radio = { MODEM_LORA, c->sf, 800, 0 };
        uint32_t toa_us = (SIM_IS_LORA(c->sf)) ? lora_toa_us(&radio, true, c->tx_len) : flrc_toa_us((c->sf == SIM_FLRC) ? 650 : 1300, c->tx_len);
        if (c->implicit) toa_us -= (8000UL << c->sf) / 812; // the header's symbols
        uint32_t tmo_us = ((d[1] << 8) | d[2]) * 125 / 2; // the period base is 62.5 us
        if (!c->hz) H->fail(H, "it sends without a frequency");
        if (d[0] != SX1280_PERIODBASE_62p5_US) H->fail(H, "period base the simulation does not know");
        c->mode = CHIP_TX;
        c->tx_cut = (tmo_us && toa_us > tmo_us);
        c->until = H->now + (TX_START_US + ((c->tx_cut) ? tmo_us : toa_us)) * 1000LL;
        f.node = H->node;
        f.radio = r;
        f.t0 = H->now + TX_START_US * 1000LL;
        f.t1 = c->until;
        f.cut = 0;
        f.preamble = (SIM_IS_LORA(c->sf)) ? (LORA_PREAMBLE * 1000000LL << c->sf) / 812.5 : (c->sf == SIM_FLRC) ? 49000 : 24600;
        f.hz = c->hz;
        f.sf = c->sf;
        f.bw_khz = 812;
        f.sync = chip_sync(c);
        f.fixed_len = (c->implicit) ? c->tx_len : 0;
#ifdef POWER_GAIN_DBM
        f.dbm = c->power - 18 + POWER_GAIN_DBM;
#else
        f.dbm = c->power - 18 + 20; // about, of the board with one reset pin
#endif
        f.len = c->tx_len;
        memcpy(f.data, c->buf, f.len);
        if (!c->tx_cut) H->air_send(H, &f);
        busy_ns = 60000;
        break; }

    case SX1280_CMD_SET_RX:
        if (d[1] || d[2]) H->fail(H, "a receive timeout, which the simulation does not have");
        c->mode = CHIP_RX;
        c->listen.since = H->now + 85000;
        c->listen.hz = c->hz;
        c->listen.sf = c->sf;
        c->listen.bw_khz = 812;
        c->listen.fixed_len = (c->implicit) ? c->tx_len : 0;
        c->listen.sync = chip_sync(c);
        chip_look(r);
        busy_ns = 85000;
        break;

    case SX1280_CMD_SET_REGULATOR_MODE:
    case SX1280_CMD_SET_AUTOFS:
        break;
    case SX1280_CMD_GET_STATUS:
    case SX1280_CMD_GET_PACKET_TYPE:
    case SX1280_CMD_GET_IRQ_STATUS:
    case SX1280_CMD_GET_PACKET_STATUS:
    case SX1280_CMD_GET_RX_BUFFER_STATUS:
    case SX1280_CMD_GET_RSSI_INST:
    case SX1280_CMD_READ_REGISTER:
    case SX1280_CMD_READ_BUFFER:
        busy_ns = 0;
        break;
    default:
        H->fail(H, "command the simulation does not know");
    }
    c->busy_until = H->now + busy_ns;
}


static uint8_t chip_answer(int r, int i) // the i-th byte of a transaction
{
    tChip* c = &chip[r];
    if (!i) return 0;
    int n = i - 2; // of what a command reads
    switch (c->cmd[0]) {
    case SX1280_CMD_READ_REGISTER: return (i < 4) ? 0 : c->reg[(((c->cmd[1] << 8) | c->cmd[2]) + i - 4) & 0xFFF];
    case SX1280_CMD_READ_BUFFER: return (i < 3) ? 0 : c->buf[(uint8_t)(c->cmd[1] + i - 3)];
    case SX1280_CMD_GET_PACKET_TYPE: return c->packet_type;
    case SX1280_CMD_GET_IRQ_STATUS: return (n == 0) ? c->irq >> 8 : (n == 1) ? c->irq : 0;
    case SX1280_CMD_GET_RX_BUFFER_STATUS: return (n == 0) ? c->heard.len : 0;
    case SX1280_CMD_GET_PACKET_STATUS:
        if (!SIM_IS_LORA(c->sf)) return (n == 1) ? std::clamp(-2 * c->heard.rssi, 0.0f, 255.0f) : 0; // the first byte is not used
        if (n == 0) return std::clamp(-2 * (c->heard.rssi - ((SIM_IS_LORA(c->sf) && c->heard.snr < 0) ? c->heard.snr : 0)), 0.0f, 240.0f);
        return (n == 1) ? (uint8_t)(int8_t)std::clamp(4 * c->heard.snr, -120.0f, 50.0f) : 0;
    case SX1280_CMD_GET_RSSI_INST:
        return (n == 0 && c->mode == CHIP_RX) ? std::clamp(-2 * H->air_rssi(H, r, c->listen.hz), 0.0f, 255.0f) : 255;
    }
    return 0;
}
