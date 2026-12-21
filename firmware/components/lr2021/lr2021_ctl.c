// Control of the LR2021 radio: tuning, interrupts, the continuous I/Q stream and the gain reading.
//
// Every command is a small value made by a pure function, so the start sequence can be written down
// as a table and run by one loop that knows which step failed.
#include "lr2021_ctl.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>

#include "esp_log.h"
#include "lr2021.h"
#include "lr2021_bus.h"

static const char *TAG = "lr2021_ctl";

// Commands documented by Semtech.
#define OP_WRITE_REG_MASKED     0x0105
#define OP_READ_REG             0x0106
#define OP_CLEAR_FIFO_FLAGS     0x0114
#define OP_TAKE_INTERRUPTS      0x0117
#define OP_CLEAR_RX_FIFO        0x011E
#define OP_CALIBRATE_FRONT_END  0x0123
#define OP_STANDBY              0x0128
#define OP_SET_FREQUENCY        0x0200
#define OP_SET_RX_PATH          0x0201
#define OP_SET_PACKET_TYPE      0x0207
#define OP_RECEIVE              0x020C
#define OP_SET_GAIN_STEP        0x021A
#define OP_SET_FSK_MODULATION   0x0240
// Not documented by Semtech. Discovered and described by SAMS0N1TE and Alex Beal.
#define OP_ROUTE_RAW_SAMPLES    0x0290

// Registers documented by Semtech.
#define REG_RX_FIFO_START       0xF30028u
#define REG_RX_FIFO_SIZE        0xF30030u
// Meaning of these two known from the research of SAMS0N1TE and Alex Beal.
#define REG_AUTO_GAIN           0xF30154u   // gain step in use: 4 bits from bit 20
#define REG_POWER_NOW           0xF301A8u   // power: 9 bits from bit 18, in 0.5 dB below 0 dBm

// Argument values.
#define STANDBY_RC              0
#define RX_PATH_BELOW_1GHZ      0
#define PACKET_TYPE_FSK         2
#define FSK_NO_SHAPING          0
#define FSK_BITRATE             10000u
#define FSK_DEVIATION_HZ        5000u
#define CALIBRATION_UNIT_HZ     4000000u
#define RECEIVE_FOREVER         0xFFFFFFu
#define RAW_TO_FIFO_8BIT_IQ     0x08
#define RAW_FIFO_ON             1
#define ALL_FIFO_FLAGS          0x3F
#define WHOLE_REGISTER          0xFFFFFFFFu

#define RX_FIFO_START_1K        0x804400u
#define RX_FIFO_START_1K_ROM124 0x4400u     // the same place as ROM 1.24 reads it back, without the alias bit
#define RX_FIFO_SIZE_1K         0x3E8u      // size code for 1024 bytes, the usual queue has 256

// Numbers go to the radio with the highest byte first.
#define U8(v)   (uint8_t)(v)
#define U16(v)  U8((v) >> 8), U8(v)
#define U24(v)  U8((v) >> 16), U16(v)
#define U32(v)  U8((v) >> 24), U24(v)

// Fills the argument bytes of a command and counts them, so that the two cannot disagree.
#define ARGS(...)  .length = sizeof((uint8_t[]){__VA_ARGS__}), .args = {__VA_ARGS__}

#define ARGS_MAX 11     // the longest commands here: a masked register write and the raw sample route
_Static_assert(ARGS_MAX <= LR_BUS_MAX, "the bus layer cannot carry the longest command");

typedef struct {
    uint16_t opcode;
    bool checked;       // ask the radio afterwards whether it took the command
    uint8_t length;
    uint8_t args[ARGS_MAX];
} command_t;

typedef struct {
    const char *name;   // for the log
    command_t command;
} step_t;

static esp_err_t run(const command_t *command)
{
    if (command->checked) {
        return lr_bus_send_checked(command->opcode, command->args, command->length);
    }
    return lr_bus_send(command->opcode, command->args, command->length);
}

static esp_err_t run_steps(const step_t *steps, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        esp_err_t err = run(&steps[i].command);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "I/Q start: %s failed: %s", steps[i].name, esp_err_to_name(err));
            return err;
        }
    }
    return ESP_OK;
}

// Commands used in more than one place.

static command_t frequency_command(uint32_t hz)
{
    return (command_t){.opcode = OP_SET_FREQUENCY, .checked = true, ARGS(U32(hz))};
}

static command_t calibration_command(uint32_t hz)
{
    // The radio takes up to three frequencies. Zero marks the two that are not used.
    uint32_t units = hz / CALIBRATION_UNIT_HZ;
    return (command_t){.opcode = OP_CALIBRATE_FRONT_END, .checked = true, ARGS(U16(units), U16(0), U16(0))};
}

static command_t register_command(uint32_t address, uint32_t value)
{
    return (command_t){
        .opcode = OP_WRITE_REG_MASKED, .checked = true, ARGS(U24(address), U32(WHOLE_REGISTER), U32(value)),
    };
}

static command_t clear_fifo_flags_command(void)
{
    return (command_t){.opcode = OP_CLEAR_FIFO_FLAGS, ARGS(ALL_FIFO_FLAGS, ALL_FIFO_FLAGS)};
}

// Queries. Both write their result only after the bus reported success.

static esp_err_t query_u32(uint16_t opcode, const uint8_t *args, size_t length, uint32_t *value)
{
    uint8_t answer[4] = {0};
    esp_err_t err = lr_bus_query(opcode, args, length, answer, sizeof(answer));
    if (err != ESP_OK) {
        return err;
    }
    *value = (uint32_t)answer[0] << 24 | (uint32_t)answer[1] << 16 | (uint32_t)answer[2] << 8 | answer[3];
    return ESP_OK;
}

static esp_err_t read_register(uint32_t address, uint32_t *value)
{
    const uint8_t args[] = {U24(address), 1};   // one word
    return query_u32(OP_READ_REG, args, sizeof(args), value);
}

// The radio accepts register writes without saying whether they took effect, and a queue of the wrong
// size or place would only show later as a damaged stream. So the settings are read back.
static esp_err_t verify_rx_fifo(void)
{
    uint32_t start = 0;
    esp_err_t err = read_register(REG_RX_FIFO_START, &start);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I/Q start: reading the queue start failed: %s", esp_err_to_name(err));
        return err;
    }
    uint32_t size = 0;
    err = read_register(REG_RX_FIFO_SIZE, &size);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I/Q start: reading the queue size failed: %s", esp_err_to_name(err));
        return err;
    }

    bool start_ok = start == RX_FIFO_START_1K || start == RX_FIFO_START_1K_ROM124;
    if (!start_ok || size != RX_FIFO_SIZE_1K) {
        ESP_LOGW(TAG, "I/Q start: receive queue not set, start 0x%" PRIx32 ", size 0x%" PRIx32, start, size);
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

esp_err_t lr_ctl_set_frequency(uint32_t hz)
{
    command_t command = frequency_command(hz);
    return run(&command);
}

esp_err_t lr_ctl_calibrate_front_end(uint32_t hz)
{
    command_t command = calibration_command(hz);
    return run(&command);
}

esp_err_t lr_ctl_take_interrupts(uint32_t *flags)
{
    // Never retried here: the radio clears the flags as it answers, a second query would lose them.
    return query_u32(OP_TAKE_INTERRUPTS, NULL, 0, flags);
}

esp_err_t lr2021_iq_start(const lr_iq_cfg_t *cfg)
{
    const step_t setup[] = {
        {"standby", {.opcode = OP_STANDBY, .checked = true, ARGS(STANDBY_RC)}},
        // An ordinary packet type has to be active before the calibration, also when the stream is
        // restarted: calibrating in raw mode upsets the receiver.
        {"packet type", {.opcode = OP_SET_PACKET_TYPE, .checked = true, ARGS(PACKET_TYPE_FSK)}},
        {"front-end calibration", calibration_command(cfg->freq_hz)},
        {"frequency", frequency_command(cfg->freq_hz)},
        {"receive path", {.opcode = OP_SET_RX_PATH, .checked = true, ARGS(RX_PATH_BELOW_1GHZ, cfg->boost)}},
        {"gain step", {.opcode = OP_SET_GAIN_STEP, .checked = true, ARGS(cfg->gain_step)}},
        // Nothing is demodulated. The command is here for its filter code, the rest only has to be valid.
        {"FSK filter", {.opcode = OP_SET_FSK_MODULATION, .checked = true,
                        ARGS(U32(FSK_BITRATE), FSK_NO_SHAPING, cfg->input_code, U24(FSK_DEVIATION_HZ))}},
        {"raw sample route", {.opcode = OP_ROUTE_RAW_SAMPLES, .checked = true,
                              ARGS(cfg->input_code, U32(cfg->rate_hz), RAW_TO_FIFO_8BIT_IQ, U32(0u), RAW_FIFO_ON)}},
        {"queue start", register_command(REG_RX_FIFO_START, RX_FIFO_START_1K)},
        {"queue size", register_command(REG_RX_FIFO_SIZE, RX_FIFO_SIZE_1K)},
        {"clearing the queue flags", clear_fifo_flags_command()},
        {"receive", {.opcode = OP_RECEIVE, ARGS(U24(RECEIVE_FOREVER))}},
    };
    // The receiver already runs while the queue is verified. Drop what came in meanwhile, so that the
    // stream begins with an empty queue and no old flags.
    const step_t fresh_start[] = {
        {"emptying the queue", {.opcode = OP_CLEAR_RX_FIFO}},
        {"clearing the queue flags again", clear_fifo_flags_command()},
    };

    esp_err_t err = run_steps(setup, sizeof(setup) / sizeof(setup[0]));
    if (err != ESP_OK) {
        return err;
    }
    err = verify_rx_fifo();
    if (err != ESP_OK) {
        return err;
    }
    return run_steps(fresh_start, sizeof(fresh_start) / sizeof(fresh_start[0]));
}

esp_err_t lr2021_gain(uint8_t *step, int *rssi_half_db)
{
    // No log on an error: this is called all the time while samples stream, the caller decides.
    uint32_t gain = 0;
    esp_err_t err = read_register(REG_AUTO_GAIN, &gain);
    if (err != ESP_OK) {
        return err;
    }
    uint32_t power = 0;
    err = read_register(REG_POWER_NOW, &power);
    if (err != ESP_OK) {
        return err;
    }
    *step = (uint8_t)(gain >> 20 & 0xF);
    *rssi_half_db = -(int)(power >> 18 & 0x1FF);
    return ESP_OK;
}
