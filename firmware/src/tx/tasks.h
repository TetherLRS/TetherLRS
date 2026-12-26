//*******************************************************
// Copyright (c) TetherLRS project
// GPL3
// https://www.gnu.org/licenses/gpl-3.0.html
//*******************************************************
// What the CLI, the display and MAVLink ask the main loop for, in the order they do
//*******************************************************
#ifndef TX_TASKS_H
#define TX_TASKS_H
#pragma once


#include <inttypes.h>
#include <string.h>


typedef enum : uint8_t {
    TASK_NONE = 0,

    TASK_BIND_START, // value: the slot the receiver gets, BIND_SLOT_KEEP: it keeps its own
    TASK_BIND_STOP,
    TASK_SYSTEM_BOOT,
    TASK_RESTART_CONTROLLER,

    TASK_RX_PARAM_SET,
    TASK_PARAM_STORE,
    TASK_PARAM_RELOAD,
    TASK_CHANGE_CONFIG_ID, // value: the new one
    TASK_GET_RX_LOG, // the page rx_log_wanted
    TASK_SELECT_RX, // the receiver the parameters and stats are of, value: its slot

    TASK_ESPBRIDGE_FLASH,
    TASK_ESPBRIDGE_PASSTHROUGH,
    TASK_ESPBRIDGE_GET_PASSWORD, // TCP, UDP, UDPSTA
    TASK_ESPBRIDGE_SET_PASSWORD, // Str()
    TASK_ESPBRIDGE_GET_NETWORK_SSID, // UDPSTA
    TASK_ESPBRIDGE_SET_NETWORK_SSID, // Str()

    TASK_HC04BRIDGE_PASSTHROUGH,
    TASK_HC04BRIDGE_GETPIN,
    TASK_HC04BRIDGE_SETPIN, // value: the pin
} TX_TASK_ENUM;


class tTxTasks
{
  public:
    void Set(uint8_t task, uint16_t value = 0)
    {
        if (num && queue[num - 1].task == task && queue[num - 1].value == value) return; // it is about to be done
        if (num >= sizeof(queue) / sizeof(queue[0])) return;
        queue[num++] = { task, value };
    }

    void SetStr(uint8_t task, const char* const s)
    {
        strncpy(str, s, sizeof(str) - 1);
        str[sizeof(str) - 1] = '\0';
        Set(task);
    }

    uint8_t Next(void) // TASK_NONE: there is none
    {
        if (!num) return TASK_NONE;
        tItem item = queue[0];
        num--;
        for (uint8_t i = 0; i < num; i++) queue[i] = queue[i + 1];
        value = item.value;
        return item.task;
    }

    // the next one starts the radio over, stops its loop, or takes back what is not stored
    bool EndsLink(void) const
    {
        switch ((num) ? queue[0].task : TASK_NONE) {
        case TASK_PARAM_RELOAD: case TASK_CHANGE_CONFIG_ID: case TASK_RESTART_CONTROLLER: case TASK_SYSTEM_BOOT:
        case TASK_ESPBRIDGE_FLASH: case TASK_ESPBRIDGE_PASSTHROUGH: case TASK_HC04BRIDGE_PASSTHROUGH:
            return true;
        }
        return false;
    }

    // of the one Next() gave
    uint16_t Value(void) const { return value; }
    char* Str(void) { return str; }

  private:
    typedef struct {
        uint8_t task;
        uint16_t value;
    } tItem;

    tItem queue[8];
    uint8_t num;
    uint16_t value;
    char str[32 + 1];
};


#endif // TX_TASKS_H
