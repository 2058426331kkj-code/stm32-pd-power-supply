#include "display.h"
#include "board.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SSD1306 page-addressed GDDRAM model fed by the real display driver. */
static uint8_t ram[8][128];
static uint8_t written[8][128];
static unsigned page, column, transactions, data_bytes, assertions, max_length;
static unsigned fail_at;
static uint32_t fake_now;
static bool page_mode, panel_on;
#define CHECK(x) do { ++assertions; if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

uint32_t board_millis(void) { return fake_now; }

bool board_i2c_write(uint8_t addr7, const uint8_t *data, uint16_t length,
                     uint32_t timeout_ms)
{
    CHECK(addr7 == 0x3cu);
    CHECK(data != NULL && length >= 2u && length <= 17u);
    CHECK(timeout_ms <= 5u);
    ++transactions;
    if (length > max_length) max_length = length;
    if (transactions == fail_at) return false;
    if (data[0] == 0x40u) {
        CHECK(panel_on && page_mode);
        CHECK(page < 8u && column < 128u);
        CHECK((unsigned)length - 1u <= 128u - column);
        for (unsigned i = 1; i < length; ++i) {
            CHECK(written[page][column] == 0u);
            written[page][column] = 1u;
            ram[page][column++] = data[i];
            ++data_bytes;
        }
    } else {
        CHECK(data[0] == 0u);
        for (unsigned i = 1; i < length; ++i) {
            uint8_t cmd = data[i];
            if (cmd <= 0x0fu) column = (column & 0xf0u) | cmd;
            else if (cmd >= 0x10u && cmd <= 0x1fu) column = (column & 0x0fu) | ((unsigned)(cmd & 0x0fu) << 4);
            else if (cmd >= 0xb0u && cmd <= 0xb7u) page = cmd - 0xb0u;
            else if (cmd == 0xaeu) panel_on = false;
            else if (cmd == 0xafu) panel_on = true;
            else if (cmd == 0x20u) {
                CHECK(++i < length);
                page_mode = data[i] == 0x02u;
            } else if (cmd == 0xd5u || cmd == 0xa8u || cmd == 0xd3u ||
                       cmd == 0x8du || cmd == 0xdau || cmd == 0x81u ||
                       cmd == 0xd9u || cmd == 0xdbu) {
                CHECK(++i < length);
            } else CHECK(cmd == 0x40u || cmd == 0xa1u || cmd == 0xc8u ||
                         cmd == 0xa4u || cmd == 0xa6u);
        }
    }
    return true;
}

static void begin_capture(void)
{
    memset(written, 0, sizeof(written));
    data_bytes = 0;
}

static void capture_frame(const power_t *p, const power_measurement_t *m)
{
    unsigned initial = transactions;
    begin_capture();
    for (unsigned n = 0; n < 72u; ++n) {
        unsigned before = transactions;
        CHECK(display_service(p, m, fake_now));
        CHECK(transactions - before == 1u);
    }
    CHECK(transactions - initial == 72u);
    CHECK(data_bytes == 1024u);
    for (unsigned y = 0; y < 8u; ++y)
        for (unsigned x = 0; x < 128u; ++x) CHECK(written[y][x] == 1u);
    CHECK(display_service(p, m, fake_now));
    CHECK(transactions - initial == 72u);
}

static void export_pbm(const char *directory, const char *name)
{
    char path[1024];
    int count = snprintf(path, sizeof(path), "%s/%s.pbm", directory, name);
    CHECK(count > 0 && (size_t)count < sizeof(path));
    FILE *file = NULL;
    CHECK(fopen_s(&file, path, "wb") == 0 && file != NULL);
    CHECK(fprintf(file, "P1\n# Real display.c I2C output; 1 = OLED lit pixel\n128 64\n") > 0);
    unsigned lit = 0;
    for (unsigned y = 0; y < 64u; ++y) {
        for (unsigned x = 0; x < 128u; ++x) {
            unsigned bit = (ram[y / 8u][x] >> (y % 8u)) & 1u;
            lit += bit;
            CHECK(fprintf(file, "%u%c", bit, x == 127u ? '\n' : ' ') > 0);
        }
    }
    CHECK(fclose(file) == 0);
    CHECK(lit > 100u && lit < 8192u);
    printf("Rendered %s (%u lit pixels)\n", path, lit);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    power_t p;
    power_measurement_t m = {0};
    fake_now = 0;
    fail_at = 1u;
    CHECK(!display_init());
    fail_at = 0;
    CHECK(display_init());
    CHECK(panel_on && page_mode);
    power_init(&p, fake_now);
    capture_frame(&p, &m);
    uint8_t boot[8][128];
    memcpy(boot, ram, sizeof(boot));
    export_pbm(argv[1], "display-startup");

    /* Failed address/data transfers propagate failure without advancing a chunk. */
    fake_now = 100u;
    begin_capture();
    fail_at = transactions + 1u;
    CHECK(!display_service(&p, &m, fake_now));
    CHECK(data_bytes == 0u);
    fail_at = 0;
    CHECK(display_service(&p, &m, fake_now));
    fail_at = transactions + 1u;
    CHECK(!display_service(&p, &m, fake_now));
    CHECK(data_bytes == 0u);
    fail_at = 0;
    for (unsigned n = 0; n < 71u; ++n) CHECK(display_service(&p, &m, fake_now));
    CHECK(data_bytes == 1024u);
    CHECK(memcmp(boot, ram, sizeof(boot)) == 0);

    fake_now = 200u;
    m = (power_measurement_t){fake_now, 4980u, 1600u, 4980u, 1600u, true};
    power_trip(&p, FAULT_OVERCURRENT, fake_now);
    capture_frame(&p, &m);
    CHECK(memcmp(boot, ram, sizeof(boot)) != 0);
    export_pbm(argv[1], "display-fault");
    CHECK(max_length == 17u);
    printf("PASS display: %u assertions, %u transactions, max payload %u bytes; startup/fault rendering, bounds, pacing, I2C failure propagation and retry\n", assertions, transactions, max_length);
    return 0;
}
