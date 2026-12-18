#include "lr2021.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define HOST            SPI2_HOST
#define BUSY_LIMIT_US   100000
#define CMD_MAX         32

// Opcodes of the datasheet, and the raw route.
#define OP_READ_FIFO        0x0001
#define OP_WRITE_FIFO       0x0002
#define OP_GET_STATUS       0x0100
#define OP_GET_VERSION      0x0101
#define OP_WRITE_REG32      0x0105
#define OP_READ_REG32       0x0106
#define OP_GET_ERRORS       0x0110
#define OP_CLEAR_ERRORS     0x0111
#define OP_SET_DIO_FUNC     0x0112
#define OP_CLEAR_FIFO_IRQ   0x0114
#define OP_SET_DIO_IRQ      0x0115
#define OP_GET_CLEAR_IRQ    0x0117
#define OP_GET_FIFO_IRQ     0x011B
#define OP_GET_RX_LEVEL     0x011C
#define OP_CLEAR_RX_FIFO    0x011E
#define OP_CLEAR_TX_FIFO    0x011F
#define OP_CONFIG_XOSC      0x0131
#define OP_SET_REG_MODE     0x0121
#define OP_CALIBRATE        0x0122
#define OP_CALIB_FE         0x0123
#define OP_SET_SLEEP        0x0127
#define OP_SET_STANDBY      0x0128
#define OP_SET_RF_FREQ      0x0200
#define OP_SET_RX_PATH      0x0201
#define OP_SET_PA_CFG       0x0202
#define OP_SET_TX_PARAMS    0x0203
#define OP_SET_FALLBACK     0x0206
#define OP_SET_PKT_TYPE     0x0207
#define OP_SET_RX           0x020C
#define OP_SET_TX           0x020D
#define OP_SEL_PA           0x020F
#define OP_GET_RX_PKT_LEN   0x0212
#define OP_SET_GAIN         0x021A
#define OP_LORA_MOD         0x0220
#define OP_LORA_PKT         0x0221
#define OP_LORA_SYNC        0x0223
#define OP_LORA_PKT_STATUS  0x022A
#define OP_FSK_MOD          0x0240
#define OP_RAW_ROUTE        0x0290

#define IRQ_HEADER_ERR  (1u << 9)
#define IRQ_PA_OCP      (1u << 11)
#define IRQ_ERROR       (1u << 16)
#define IRQ_CMD_ERROR   (1u << 17)
#define IRQ_RX_DONE     (1u << 18)
#define IRQ_TX_DONE     (1u << 19)
#define IRQ_TIMEOUT     (1u << 21)
#define IRQ_CRC_ERR     (1u << 22)
#define IRQ_LEN_ERR     (1u << 23)

static const char *TAG = "lr2021";

static spi_device_handle_t s_dev;
static uint8_t *s_dma_tx;       // cache-line aligned, internal, DMA capable
static uint8_t *s_dma_rx;
static esp_err_t s_last_err;    // of the last failed frame, for the statistics
static uint16_t s_last_op;      // opcode of the last command sent
static int s_busy_confirm;      // further reads of BUSY that must all be low before a frame
static lr_bus_stat_t s_bus;

// BUSY low, read 1 + s_busy_confirm times in a row (about 30 ns apart): a short spike induced on
// the wire must not let a command through while the radio is still busy.
static bool busy_low(void)
{
    if (gpio_get_level(LR_PIN_BUSY) != 0) {
        return false;
    }
    for (int i = 0; i < s_busy_confirm; i++) {
        if (gpio_get_level(LR_PIN_BUSY) != 0) {
            s_bus.busy_glitches++;
            return false;
        }
    }
    return true;
}

static esp_err_t wait_ready(void)
{
    if (busy_low()) {
        return ESP_OK;
    }
    s_bus.busy_waits++;
    int64_t end = esp_timer_get_time() + BUSY_LIMIT_US;
    int spins = 0;
    while (!busy_low()) {
        if (++spins > 400) {            // a long command (calibration, reset): let others run
            vTaskDelay(1);
        }
        if (esp_timer_get_time() > end) {
            ESP_LOGW(TAG, "BUSY stays high");
            s_last_err = ESP_ERR_TIMEOUT;
            return ESP_ERR_TIMEOUT;
        }
    }
    return ESP_OK;
}

static esp_err_t note(esp_err_t err)
{
    if (err != ESP_OK) {
        s_last_err = err;
    }
    return err;
}

// One chip-select frame. Every frame goes by DMA, and the SPI driver copies a buffer it cannot
// hand to the DMA as it is into a new block of internal DMA-capable RAM, the scarcest memory on
// this board: with the map and internet radio open there was none at times, frames failed with
// ESP_ERR_NO_MEM and the radio looked dead (2026-12-13). What goes out therefore comes from
// s_dma_tx, which the DMA takes as it is. What comes back must fill whole cache lines, so a frame
// that reads an answer still gets a small copy; when memory is short it is tried again briefly.
// Nothing reaches the bus before the copy exists, so a retry repeats nothing.
#define NOMEM_TRIES 6
#define NOMEM_WAIT_US 20

static esp_err_t transmit(spi_transaction_t *t)
{
    esp_err_t err = ESP_OK;
    for (int i = 0; i < NOMEM_TRIES; i++) {
        err = spi_device_polling_transmit(s_dev, t);
        if (err != ESP_ERR_NO_MEM) {
            break;
        }
        s_bus.nomem_waits++;
        esp_rom_delay_us(NOMEM_WAIT_US);
    }
    return note(err);
}

static esp_err_t frame(const uint8_t *tx, uint8_t *rx, size_t n)
{
    ESP_RETURN_ON_ERROR(wait_ready(), TAG, "busy");
    memcpy(s_dma_tx, tx, n);
    spi_transaction_t t = {.length = n * 8, .tx_buffer = s_dma_tx};
    if (rx != NULL && n <= 4) {
        t.flags = SPI_TRANS_USE_RXDATA;
    } else if (rx != NULL) {
        t.rx_buffer = s_dma_rx;
    }
    esp_err_t err = transmit(&t);
    if (rx != NULL && err == ESP_OK) {
        memcpy(rx, n <= 4 ? t.rx_data : s_dma_rx, n);
    }
    return err;
}

static esp_err_t cmd(uint16_t op, const uint8_t *args, size_t n)
{
    uint8_t b[CMD_MAX + 2] = {(uint8_t)(op >> 8), (uint8_t)op};
    if (n > CMD_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (n > 0) {
        memcpy(b + 2, args, n);
    }
    s_last_op = op;
    return frame(b, NULL, n + 2);
}

// A command with an answer: the answer comes in a second frame, after two status bytes.
static esp_err_t query(uint16_t op, const uint8_t *args, size_t n, uint8_t *out, size_t m)
{
    ESP_RETURN_ON_ERROR(cmd(op, args, n), TAG, "cmd %04x", op);
    uint8_t zero[CMD_MAX + 2] = {0};
    uint8_t in[CMD_MAX + 2];
    if (m > CMD_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }
    ESP_RETURN_ON_ERROR(frame(zero, in, m + 2), TAG, "read %04x", op);
    memcpy(out, in + 2, m);
    return ESP_OK;
}

// Status of the last command: 2 = done, 3 = done with data, 0 and 1 = refused.
static int last_status(void)
{
    const int st = lr2021_get_status();
    return st < 0 ? -1 : (st >> 9) & 7;
}

int lr2021_get_status(void)
{
    uint8_t tx[4] = {OP_GET_STATUS >> 8, OP_GET_STATUS & 0xFF};
    uint8_t rx[4];
    if (frame(tx, rx, 2) != ESP_OK) {
        return -1;
    }
    s_last_op = OP_GET_STATUS;
    return rx[0] << 8 | rx[1];
}

static esp_err_t cmd_checked(uint16_t op, const uint8_t *args, size_t n)
{
    ESP_RETURN_ON_ERROR(cmd(op, args, n), TAG, "cmd %04x", op);
    int status = last_status();
    if (status != 2 && status != 3) {
        ESP_LOGW(TAG, "command %04x refused (status %d)", op, status);
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

static esp_err_t read_reg(uint32_t addr, uint32_t *v)
{
    const uint8_t a[4] = {(uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr, 1};
    uint8_t b[4];
    ESP_RETURN_ON_ERROR(query(OP_READ_REG32, a, 4, b, 4), TAG, "reg");
    *v = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
    return ESP_OK;
}

static esp_err_t write_reg(uint32_t addr, uint32_t v)
{
    const uint8_t a[11] = {(uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr, 255, 255, 255, 255,
                           (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
    return cmd_checked(OP_WRITE_REG32, a, sizeof(a));
}

static esp_err_t add_device(int spi_hz)
{
    const spi_device_interface_config_t dev = {
        .mode = 0,
        .clock_speed_hz = spi_hz,
        .spics_io_num = LR_PIN_NSS,
        .queue_size = 1,
        .cs_ena_pretrans = 1,
    };
    ESP_RETURN_ON_ERROR(spi_bus_add_device(HOST, &dev, &s_dev), TAG, "device");
    const esp_err_t err = spi_device_acquire_bus(s_dev, portMAX_DELAY);    // the only device: never released
    if (err != ESP_OK) {
        spi_bus_remove_device(s_dev);
        s_dev = NULL;
    }
    return err;
}

// Can be called again after a failure: the radio task tries every few seconds.
esp_err_t lr2021_bus_init(int spi_hz)
{
    if (s_dev != NULL) {
        return ESP_OK;
    }
    // The DMA buffers before the bus: a bus opened without them stayed half open, and every later
    // attempt found it taken. Short of DMA RAM at start-up, the next attempt finds some.
    if (s_dma_tx == NULL) {
        s_dma_tx = heap_caps_aligned_calloc(64, 1, 320, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    }
    if (s_dma_rx == NULL) {
        s_dma_rx = heap_caps_aligned_calloc(64, 1, LR_READ_MAX, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    }
    if (s_dma_tx == NULL || s_dma_rx == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const gpio_config_t out = {.pin_bit_mask = 1ULL << LR_PIN_RST, .mode = GPIO_MODE_OUTPUT};
    // No pull resistor on BUSY: the radio looks at this line when it leaves reset, and with the
    // P4's pull-down on it most resets ended in a radio that did not answer (2026-12-13).
    const gpio_config_t in = {.pin_bit_mask = 1ULL << LR_PIN_BUSY, .mode = GPIO_MODE_INPUT};
    const gpio_config_t irq = {.pin_bit_mask = 1ULL << LR_PIN_DIO11, .mode = GPIO_MODE_INPUT,
                               .pull_down_en = GPIO_PULLDOWN_ENABLE};
    gpio_set_level(LR_PIN_RST, 1);
    ESP_RETURN_ON_ERROR(gpio_config(&out), TAG, "gpio");
    ESP_RETURN_ON_ERROR(gpio_config(&in), TAG, "gpio");
    ESP_RETURN_ON_ERROR(gpio_config(&irq), TAG, "gpio");
    const spi_bus_config_t bus = {
        .mosi_io_num = LR_PIN_MOSI,
        .miso_io_num = LR_PIN_MISO,
        .sclk_io_num = LR_PIN_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LR_READ_MAX,
        .isr_cpu_id = xPortGetCoreID() == 0 ? ESP_INTR_CPU_AFFINITY_0 : ESP_INTR_CPU_AFFINITY_1,
    };
    esp_err_t err = spi_bus_initialize(HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "bus: %s", esp_err_to_name(err));
        return err;
    }
    err = add_device(spi_hz);
    if (err != ESP_OK) {
        spi_bus_free(HOST);     // whole again for the next attempt
    }
    return err;
}

esp_err_t lr2021_set_clock(int spi_hz)
{
    spi_device_release_bus(s_dev);
    ESP_RETURN_ON_ERROR(spi_bus_remove_device(s_dev), TAG, "remove");
    return add_device(spi_hz);
}

static int s_xta = -1;
static int s_xtb = -1;

void lr2021_set_xosc(int xta, int xtb)
{
    s_xta = xta > 47 ? 47 : xta;
    s_xtb = xtb > 47 ? 47 : xtb;
}

esp_err_t lr2021_setup(lr_info_t *info)
{
    memset(info, 0, sizeof(*info));
    gpio_set_level(LR_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
    gpio_set_level(LR_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t v[2] = {0};
    ESP_RETURN_ON_ERROR(query(OP_GET_VERSION, NULL, 0, v, 2), TAG, "version");
    info->rom_major = v[0];
    info->rom_minor = v[1];
    int khz = 0;
    spi_device_get_actual_freq(s_dev, &khz);
    info->spi_hz = khz * 1000;
    if (v[0] != 1 || v[1] != 24) {
        ESP_LOGW(TAG, "unexpected ROM %u.%u", v[0], v[1]);
        return ESP_ERR_INVALID_VERSION;
    }
    const uint8_t rc = 0;
    const uint8_t ldo = 0;
    const uint8_t fallback = 1;         // standby on the RC oscillator after TX
    const uint8_t all = 0x6F;
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_STANDBY, &rc, 1), TAG, "standby");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_CLEAR_ERRORS, NULL, 0), TAG, "clear");
    if (s_xta >= 0 && s_xtb >= 0) {
        const uint8_t xo[3] = {(uint8_t)s_xta, (uint8_t)s_xtb, 0};
        ESP_RETURN_ON_ERROR(cmd_checked(OP_CONFIG_XOSC, xo, 3), TAG, "xosc");
    }
    // The module has a plain 32 MHz crystal: no TCXO supply to switch on.
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_REG_MODE, &ldo, 1), TAG, "regulator");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_FALLBACK, &fallback, 1), TAG, "fallback");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_CALIBRATE, &all, 1), TAG, "calibrate");
    uint8_t err[2] = {0};
    ESP_RETURN_ON_ERROR(query(OP_GET_ERRORS, NULL, 0, err, 2), TAG, "errors");
    info->errors = (uint16_t)((err[0] << 8) | err[1]);
    return ESP_OK;
}

static esp_err_t set_frequency(uint32_t hz)
{
    const uint8_t f[4] = {(uint8_t)(hz >> 24), (uint8_t)(hz >> 16), (uint8_t)(hz >> 8), (uint8_t)hz};
    return cmd_checked(OP_SET_RF_FREQ, f, 4);
}

// Front-end calibration around the frequency. Only in a normal packet type: in the raw one it
// spoils the receiver (beala/lr2021-re).
static esp_err_t calibrate_front_end(uint32_t hz)
{
    const uint16_t cell = (uint16_t)(hz / 4000000u);
    const uint8_t a[6] = {(uint8_t)(cell >> 8), (uint8_t)cell};
    return cmd_checked(OP_CALIB_FE, a, sizeof(a));
}

esp_err_t lr2021_iq_start(const lr_iq_cfg_t *cfg)
{
    const uint8_t rc = 0;
    const uint8_t fsk = 2;
    const uint8_t path[2] = {0, cfg->boost};                // sub-GHz input
    // 10 kbit/s FSK with 5 kHz deviation: only its receive filter (input_code) matters here.
    const uint8_t mod[9] = {0, 0, 0x27, 0x10, 0, cfg->input_code, 0, 0x13, 0x88};
    const uint32_t r = cfg->rate_hz;
    // Source 0 (8-bit I, Q) at an explicit rate into the receive FIFO.
    const uint8_t route[11] = {cfg->input_code, (uint8_t)(r >> 24), (uint8_t)(r >> 16), (uint8_t)(r >> 8),
                               (uint8_t)r, 0x08, 0, 0, 0, 0, 1};
    const uint8_t clear[2] = {0x3F, 0x3F};
    const uint8_t forever[3] = {0xFF, 0xFF, 0xFF};
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_STANDBY, &rc, 1), TAG, "standby");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_PKT_TYPE, &fsk, 1), TAG, "type");
    ESP_RETURN_ON_ERROR(calibrate_front_end(cfg->freq_hz), TAG, "fe");
    ESP_RETURN_ON_ERROR(set_frequency(cfg->freq_hz), TAG, "freq");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_RX_PATH, path, 2), TAG, "path");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_GAIN, &cfg->gain_step, 1), TAG, "gain");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_FSK_MOD, mod, 9), TAG, "fsk");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_RAW_ROUTE, route, 11), TAG, "route");
    // Receive FIFO of 1024 bytes instead of 256 (documented RAM area and size code).
    ESP_RETURN_ON_ERROR(write_reg(0xF30028, 0x804400), TAG, "fifo base");
    ESP_RETURN_ON_ERROR(write_reg(0xF30030, 0x3E8), TAG, "fifo size");
    ESP_RETURN_ON_ERROR(cmd(OP_CLEAR_FIFO_IRQ, clear, 2), TAG, "irq");
    ESP_RETURN_ON_ERROR(cmd(OP_SET_RX, forever, 3), TAG, "rx");
    uint32_t base = 0;
    uint32_t size = 0;
    ESP_RETURN_ON_ERROR(read_reg(0xF30028, &base), TAG, "fifo base");
    ESP_RETURN_ON_ERROR(read_reg(0xF30030, &size), TAG, "fifo size");
    if ((base != 0x804400 && base != 0x4400) || size != 0x3E8) {
        ESP_LOGW(TAG, "FIFO not extended: base %x size %x", (unsigned)base, (unsigned)size);
        return ESP_ERR_INVALID_STATE;
    }
    ESP_RETURN_ON_ERROR(cmd(OP_CLEAR_RX_FIFO, NULL, 0), TAG, "fifo");
    return cmd(OP_CLEAR_FIFO_IRQ, clear, 2);
}

int lr2021_fifo_level(void)
{
    const uint8_t op[4] = {OP_GET_RX_LEVEL >> 8, OP_GET_RX_LEVEL & 0xFF};
    const uint8_t zero[4] = {0};
    uint8_t in[4];
    s_last_op = OP_GET_RX_LEVEL;
    if (frame(op, NULL, 2) != ESP_OK || frame(zero, in, 4) != ESP_OK) {
        return ESP_FAIL;
    }
    return (in[2] << 8) | in[3];
}

int lr2021_fifo_flags(void)
{
    uint8_t f[2];
    return query(OP_GET_FIFO_IRQ, NULL, 0, f, 2) == ESP_OK ? f[0] : ESP_FAIL;
}

const uint8_t *lr2021_fifo_read(size_t bytes)
{
    if (wait_ready() != ESP_OK) {
        return NULL;
    }
    // The opcode first, with chip select held, so the samples land at the start of the aligned
    // buffer. (Sent as the driver's command phase instead, the radio did not take it.) Neither
    // part needs a copy from the SPI driver (see frame()).
    s_dma_tx[0] = OP_READ_FIFO >> 8;
    s_dma_tx[1] = OP_READ_FIFO & 0xFF;
    spi_transaction_t op = {
        .flags = SPI_TRANS_CS_KEEP_ACTIVE | SPI_TRANS_DMA_BUFFER_ALIGN_MANUAL,
        .length = 16,
        .tx_buffer = s_dma_tx,
    };
    if (note(spi_device_polling_transmit(s_dev, &op)) != ESP_OK) {
        return NULL;
    }
    s_last_op = OP_READ_FIFO;
    spi_transaction_t t = {
        .flags = SPI_TRANS_DMA_BUFFER_ALIGN_MANUAL,
        .length = bytes * 8,
        .rx_buffer = s_dma_rx,
    };
    return note(spi_device_transmit(s_dev, &t)) == ESP_OK ? s_dma_rx : NULL;
}

esp_err_t lr2021_take_error(void)
{
    const esp_err_t err = s_last_err;
    s_last_err = ESP_OK;
    return err;
}

void lr2021_set_busy_confirm(int reads)
{
    s_busy_confirm = reads < 0 ? 0 : reads > 64 ? 64 : reads;
}

int lr2021_get_busy_confirm(void)
{
    return s_busy_confirm;
}

void lr2021_bus_stat(lr_bus_stat_t *out, bool reset)
{
    *out = s_bus;
    if (reset) {
        memset(&s_bus, 0, sizeof(s_bus));
    }
}

esp_err_t lr2021_last_error(void)
{
    return s_last_err;
}

void lr2021_set_drive(int cap)
{
    static const gpio_num_t pins[] = {LR_PIN_NSS, LR_PIN_SCK, LR_PIN_MOSI, LR_PIN_RST};
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        gpio_set_drive_capability(pins[i], (gpio_drive_cap_t)(cap < 0 ? 0 : cap > 3 ? 3 : cap));
    }
}

int lr2021_get_drive(void)
{
    gpio_drive_cap_t cap = GPIO_DRIVE_CAP_DEFAULT;
    gpio_get_drive_capability(LR_PIN_SCK, &cap);
    return (int)cap;
}

esp_err_t lr2021_gain(uint8_t *step, int *rssi_half_db)
{
    uint32_t agc = 0;
    uint32_t rssi = 0;
    ESP_RETURN_ON_ERROR(read_reg(0xF30154, &agc), TAG, "agc");
    ESP_RETURN_ON_ERROR(read_reg(0xF301A8, &rssi), TAG, "rssi");
    *step = (agc >> 20) & 15;
    *rssi_half_db = -(int)((rssi >> 18) & 0x1FF);
    return ESP_OK;
}

esp_err_t lr2021_iq_stop(void)
{
    const uint8_t rc = 0;
    const uint8_t off[6] = {0xFF, 0, 0, 0, 0, 0};
    ESP_RETURN_ON_ERROR(cmd(OP_SET_STANDBY, &rc, 1), TAG, "standby");
    return cmd(OP_RAW_ROUTE, off, sizeof(off));
}

// Power amplifier settings for the sub-GHz output, one row per dBm from -9 to +22: duty cycle,
// slices and the power register. The values are the ones Semtech publishes for the LR20xx and
// RadioLib (MIT) uses: for each output the setting that draws the least current.
typedef struct {
    uint8_t duty;
    uint8_t slices;
    int8_t value;
} pa_step_t;

#define PA_MIN_DBM (-9)
#define PA_MAX_DBM 22

static const pa_step_t s_pa[PA_MAX_DBM - PA_MIN_DBM + 1] = {
    {1, 1, 8}, {2, 2, 1}, {2, 2, 3}, {2, 2, 5},   // -9..-6 dBm
    {1, 2, 13}, {2, 1, 13}, {2, 2, 11}, {2, 2, 13},   // -5..-2 dBm
    {3, 1, 12}, {1, 1, 18}, {1, 1, 20}, {1, 1, 23},   // -1..2 dBm
    {1, 1, 27}, {1, 1, 33}, {1, 2, 26}, {1, 2, 31},   // 3..6 dBm
    {1, 3, 27}, {1, 1, 37}, {1, 2, 40}, {2, 1, 38},   // 7..10 dBm
    {2, 2, 39}, {2, 4, 40}, {2, 7, 41}, {3, 2, 39},   // 11..14 dBm
    {3, 3, 39}, {3, 6, 38}, {4, 3, 37}, {4, 5, 37},   // 15..18 dBm
    {4, 7, 38}, {5, 3, 37}, {5, 6, 37}, {6, 7, 35},   // 19..22 dBm
};

static uint8_t bw_code(uint32_t bw_hz)
{
    return bw_hz <= 62500 ? 3 : bw_hz <= 125000 ? 4 : bw_hz <= 250000 ? 5 : 6;
}

static esp_err_t lora_configure(const lr_lora_cfg_t *cfg, size_t len)
{
    const uint8_t rc = 0;
    const uint8_t lora = 0;
    const bool ldro = ((1u << cfg->sf) * 1000u) / cfg->bw_hz >= 16;     // symbols of 16 ms and more
    const uint8_t mod[2] = {(uint8_t)((cfg->sf << 4) | bw_code(cfg->bw_hz)), (uint8_t)((cfg->cr << 4) | ldro)};
    const uint8_t pkt[4] = {(uint8_t)(cfg->preamble >> 8), (uint8_t)cfg->preamble, (uint8_t)len, 0x02};
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_STANDBY, &rc, 1), TAG, "standby");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_PKT_TYPE, &lora, 1), TAG, "type");
    ESP_RETURN_ON_ERROR(calibrate_front_end(cfg->freq_hz), TAG, "fe");
    ESP_RETURN_ON_ERROR(set_frequency(cfg->freq_hz), TAG, "freq");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_LORA_MOD, mod, 2), TAG, "mod");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_LORA_PKT, pkt, 4), TAG, "pkt");
    return cmd_checked(OP_LORA_SYNC, &cfg->sync_word, 1);
}

static esp_err_t irq_take(uint32_t *irq)
{
    uint8_t b[4];
    ESP_RETURN_ON_ERROR(query(OP_GET_CLEAR_IRQ, NULL, 0, b, 4), TAG, "irq");
    *irq = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
    return ESP_OK;
}

static esp_err_t irq_on_dio11(uint32_t mask)
{
    const uint8_t func[2] = {11, 0x10};
    const uint8_t cfg[5] = {11, (uint8_t)(mask >> 24), (uint8_t)(mask >> 16), (uint8_t)(mask >> 8), (uint8_t)mask};
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_DIO_FUNC, func, 2), TAG, "dio");
    return cmd_checked(OP_SET_DIO_IRQ, cfg, 5);
}

esp_err_t lr2021_lora_send(const lr_lora_cfg_t *cfg, const uint8_t *data, size_t len, uint32_t timeout_ms)
{
    if (len == 0 || len > 255) {
        return ESP_ERR_INVALID_SIZE;
    }
    const int dbm = cfg->power_dbm < PA_MIN_DBM ? PA_MIN_DBM : cfg->power_dbm > PA_MAX_DBM ? PA_MAX_DBM : cfg->power_dbm;
    const pa_step_t pa = s_pa[dbm - PA_MIN_DBM];
    const uint8_t sel = 0;                                              // sub-GHz amplifier
    const uint8_t pa_cfg[3] = {0, (uint8_t)((pa.duty << 4) | pa.slices), 16};
    const uint8_t tx_params[2] = {(uint8_t)pa.value, 0x05};           // 48 us ramp
    ESP_RETURN_ON_ERROR(lora_configure(cfg, len), TAG, "configure");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_PA_CFG, pa_cfg, 3), TAG, "pa");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SEL_PA, &sel, 1), TAG, "pa");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_TX_PARAMS, tx_params, 2), TAG, "power");
    ESP_RETURN_ON_ERROR(irq_on_dio11(IRQ_TX_DONE | IRQ_TIMEOUT | IRQ_PA_OCP | IRQ_ERROR), TAG, "irq");
    ESP_RETURN_ON_ERROR(cmd(OP_CLEAR_TX_FIFO, NULL, 0), TAG, "fifo");
    uint8_t b[257] = {OP_WRITE_FIFO >> 8, OP_WRITE_FIFO & 0xFF};
    memcpy(b + 2, data, len);
    ESP_RETURN_ON_ERROR(frame(b, NULL, len + 2), TAG, "payload");
    uint32_t irq = 0;
    ESP_RETURN_ON_ERROR(irq_take(&irq), TAG, "irq");
    const uint32_t steps = (uint32_t)((uint64_t)timeout_ms * 32768 / 1000);
    const uint8_t t[3] = {(uint8_t)(steps >> 16), (uint8_t)(steps >> 8), (uint8_t)steps};
    ESP_RETURN_ON_ERROR(cmd(OP_SET_TX, t, 3), TAG, "tx");
    int64_t end = esp_timer_get_time() + (int64_t)(timeout_ms + 200) * 1000;
    while (esp_timer_get_time() < end) {
        vTaskDelay(1);
        if (gpio_get_level(LR_PIN_DIO11) == 0) {
            continue;
        }
        ESP_RETURN_ON_ERROR(irq_take(&irq), TAG, "irq");
        if (irq & IRQ_TX_DONE) {
            return ESP_OK;
        }
        if (irq & (IRQ_TIMEOUT | IRQ_PA_OCP | IRQ_ERROR)) {
            ESP_LOGW(TAG, "TX failed, irq %08x", (unsigned)irq);
            return ESP_FAIL;
        }
    }
    irq_take(&irq);
    ESP_LOGW(TAG, "no TX done, irq %08x", (unsigned)irq);
    return (irq & IRQ_TX_DONE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t lr2021_lora_listen(const lr_lora_cfg_t *cfg)
{
    const uint8_t path[2] = {0, 4};
    const uint8_t agc = 0;
    const uint8_t forever[3] = {0xFF, 0xFF, 0xFF};
    ESP_RETURN_ON_ERROR(lora_configure(cfg, 255), TAG, "configure");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_RX_PATH, path, 2), TAG, "path");
    ESP_RETURN_ON_ERROR(cmd_checked(OP_SET_GAIN, &agc, 1), TAG, "gain");
    ESP_RETURN_ON_ERROR(cmd(OP_CLEAR_RX_FIFO, NULL, 0), TAG, "fifo");
    ESP_RETURN_ON_ERROR(irq_on_dio11(IRQ_RX_DONE | IRQ_CRC_ERR | IRQ_HEADER_ERR | IRQ_LEN_ERR), TAG, "irq");
    uint32_t irq;
    ESP_RETURN_ON_ERROR(irq_take(&irq), TAG, "irq");
    return cmd(OP_SET_RX, forever, 3);
}

int lr2021_lora_poll(uint8_t *buf, size_t cap, size_t *len, float *snr_db, float *rssi_dbm, int32_t *freq_err_hz)
{
    if (gpio_get_level(LR_PIN_DIO11) == 0) {
        return 0;
    }
    uint32_t irq = 0;
    if (irq_take(&irq) != ESP_OK) {
        return ESP_FAIL;
    }
    if ((irq & IRQ_RX_DONE) == 0) {
        return 0;
    }
    uint8_t st[9];
    if (query(OP_LORA_PKT_STATUS, NULL, 0, st, 9) != ESP_OK) {
        return ESP_FAIL;
    }
    *len = st[1];
    *snr_db = (float)(int8_t)st[2] / 4.0f;
    *rssi_dbm = -(float)st[3] - 0.5f * ((st[5] >> 1) & 1);
    int32_t f = (st[6] << 16) | (st[7] << 8) | st[8];
    *freq_err_hz = (f << 8) >> 8;
    const bool ok = (irq & (IRQ_CRC_ERR | IRQ_HEADER_ERR | IRQ_LEN_ERR)) == 0;
    size_t n = (st[1] + 63u) & ~63u;
    n = n == 0 ? 64 : n;
    const uint8_t *data = lr2021_fifo_read(n);
    if (data != NULL) {
        memcpy(buf, data, st[1] < cap ? st[1] : cap);
    }
    cmd(OP_CLEAR_RX_FIFO, NULL, 0);
    return data == NULL ? ESP_FAIL : ok ? 1 : 2;
}

esp_err_t lr2021_sleep(void)
{
    const uint8_t rc = 0;
    const uint8_t a[5] = {0};           // no retention, no timer: the next set-up resets the chip
    ESP_RETURN_ON_ERROR(cmd(OP_SET_STANDBY, &rc, 1), TAG, "standby");
    return cmd(OP_SET_SLEEP, a, sizeof(a));
}

// --- Wiring test ---

// Level of an input with the internal pull-down and with the pull-up: "0/1" means nothing drives it.
static void probe(const char *name, int pin)
{
    gpio_set_direction(pin, GPIO_MODE_INPUT);
    gpio_set_pull_mode(pin, GPIO_PULLDOWN_ONLY);
    esp_rom_delay_us(200);
    const int down = gpio_get_level(pin);
    gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
    esp_rom_delay_us(200);
    const int up = gpio_get_level(pin);
    gpio_set_pull_mode(pin, GPIO_FLOATING);
    printf("  %-18s pull-down %d, pull-up %d: %s\n", name, down, up,
           down != up ? "not driven" : down ? "driven high" : "driven low");
}

static void out(int pin, int level)
{
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, level);
}

static void bits(const uint8_t *tx, uint8_t *rx, int n)
{
    gpio_set_level(LR_PIN_NSS, 0);
    esp_rom_delay_us(10);
    for (int i = 0; i < n; i++) {
        uint8_t in = 0;
        for (int b = 7; b >= 0; b--) {
            gpio_set_level(LR_PIN_MOSI, (tx[i] >> b) & 1);
            esp_rom_delay_us(5);
            gpio_set_level(LR_PIN_SCK, 1);
            in = (uint8_t)((in << 1) | gpio_get_level(LR_PIN_MISO));
            esp_rom_delay_us(5);
            gpio_set_level(LR_PIN_SCK, 0);
        }
        rx[i] = in;
    }
    esp_rom_delay_us(10);
    gpio_set_level(LR_PIN_NSS, 1);
}

void lr2021_test_pins(void)
{
    if (s_dev != NULL) {
        spi_device_release_bus(s_dev);
        spi_bus_remove_device(s_dev);
        spi_bus_free(HOST);
        s_dev = NULL;
    }
    out(LR_PIN_NSS, 1);
    out(LR_PIN_SCK, 0);
    out(LR_PIN_MOSI, 0);
    out(LR_PIN_RST, 1);
    gpio_reset_pin(LR_PIN_MISO);
    gpio_reset_pin(LR_PIN_BUSY);
    gpio_reset_pin(LR_PIN_DIO11);
    printf("idle, NSS high:\n");
    probe("MISO  (13)", LR_PIN_MISO);
    probe("BUSY  (8)", LR_PIN_BUSY);
    probe("DIO11 (7)", LR_PIN_DIO11);
    gpio_set_level(LR_PIN_NSS, 0);
    esp_rom_delay_us(500);
    printf("NSS low (10):\n");
    probe("MISO  (13)", LR_PIN_MISO);
    probe("BUSY  (8)", LR_PIN_BUSY);
    gpio_set_level(LR_PIN_NSS, 1);
    gpio_set_level(LR_PIN_RST, 0);
    esp_rom_delay_us(2000);
    printf("RESET low (9):\n");
    probe("MISO  (13)", LR_PIN_MISO);
    probe("BUSY  (8)", LR_PIN_BUSY);
    gpio_set_level(LR_PIN_RST, 1);
    int64_t t0 = esp_timer_get_time();
    int edges = 0;
    int last = gpio_get_level(LR_PIN_BUSY);
    int64_t last_us = 0;
    printf("RESET high: BUSY %d", last);
    while (esp_timer_get_time() - t0 < 50000) {
        const int now = gpio_get_level(LR_PIN_BUSY);
        if (now != last && edges < 12) {
            last = now;
            edges++;
            last_us = esp_timer_get_time() - t0;
            printf(", %d after %d us", now, (int)last_us);
        }
    }
    printf("\n");
    const uint8_t ask[2] = {0x01, 0x01};
    const uint8_t zero[4] = {0};
    uint8_t a[4] = {0};
    uint8_t b[4] = {0};
    bits(ask, a, 2);
    esp_rom_delay_us(2000);
    bits(zero, b, 4);
    printf("version by hand: first %02x %02x, then %02x %02x %02x %02x (expected 01 18 at the end)\n", a[0], a[1],
           b[0], b[1], b[2], b[3]);
    // The lines towards the radio, read back with our own drivers off: a short or a wrong wire shows.
    printf("outputs released:\n");
    probe("NSS   (10)", LR_PIN_NSS);
    probe("SCK   (12)", LR_PIN_SCK);
    probe("MOSI  (11)", LR_PIN_MOSI);
    probe("RESET (9)", LR_PIN_RST);
}

esp_err_t lr2021_test_version(int low_ms, int wait_ms, uint8_t raw[4], int *busy_us)
{
    if (low_ms > 0) {
        gpio_set_level(LR_PIN_RST, 0);
        vTaskDelay(pdMS_TO_TICKS(low_ms));
        gpio_set_level(LR_PIN_RST, 1);
        const int64_t t0 = esp_timer_get_time();
        *busy_us = 0;
        while (esp_timer_get_time() - t0 < wait_ms * 1000) {
            if (gpio_get_level(LR_PIN_BUSY) != 0) {
                *busy_us = (int)(esp_timer_get_time() - t0);    // last time BUSY was seen high
            }
        }
    }
    const uint8_t ask[2] = {0x01, 0x01};
    const uint8_t zero[4] = {0};
    ESP_RETURN_ON_ERROR(frame(ask, NULL, 2), TAG, "ask");
    esp_rom_delay_us(100);
    return frame(zero, raw, 4);
}

uint32_t lr2021_correct_hz(uint32_t hz, int32_t ppb)
{
    const int64_t den = 1000000000LL + ppb;
    return (uint32_t)(((int64_t)hz * 1000000000LL + den / 2) / den);
}
