#include "display.h"
#include "board.h"
#include <string.h>

#define OLED_ADDRESS 0x3Cu
static uint8_t frame[8][128];
static uint8_t page, column;
static bool sending, page_addressed;
static uint32_t frame_time;

/* Compact original 5x7 column glyphs. Only characters used by this UI are stored. */
static const uint8_t digits[10][5] = {
    {0x3e,0x51,0x49,0x45,0x3e},{0,0x42,0x7f,0x40,0},
    {0x62,0x51,0x49,0x49,0x46},{0x22,0x41,0x49,0x49,0x36},
    {0x18,0x14,0x12,0x7f,0x10},{0x27,0x45,0x45,0x45,0x39},
    {0x3c,0x4a,0x49,0x49,0x30},{1,0x71,9,5,3},
    {0x36,0x49,0x49,0x49,0x36},{6,0x49,0x49,0x29,0x1e}
};
static const uint8_t letters[26][5] = {
    {0x7e,9,9,9,0x7e},{0x7f,0x49,0x49,0x49,0x36},
    {0x3e,0x41,0x41,0x41,0x22},{0x7f,0x41,0x41,0x22,0x1c},
    {0x7f,0x49,0x49,0x49,0x41},{0x7f,9,9,9,1},
    {0x3e,0x41,0x49,0x49,0x7a},{0x7f,8,8,8,0x7f},
    {0,0x41,0x7f,0x41,0},{0x20,0x40,0x41,0x3f,1},
    {0x7f,8,0x14,0x22,0x41},{0x7f,0x40,0x40,0x40,0x40},
    {0x7f,2,0x0c,2,0x7f},{0x7f,4,8,0x10,0x7f},
    {0x3e,0x41,0x41,0x41,0x3e},{0x7f,9,9,9,6},
    {0x3e,0x41,0x51,0x21,0x5e},{0x7f,9,0x19,0x29,0x46},
    {0x26,0x49,0x49,0x49,0x32},{1,1,0x7f,1,1},
    {0x3f,0x40,0x40,0x40,0x3f},{0x1f,0x20,0x40,0x20,0x1f},
    {0x3f,0x40,0x38,0x40,0x3f},{0x63,0x14,8,0x14,0x63},
    {7,8,0x70,8,7},{0x61,0x51,0x49,0x45,0x43}
};
static void character(unsigned row, unsigned cell, char c)
{
    if (row >= 8u || cell >= 21u) return;
    uint8_t glyph[5] = {0};
    if (c >= '0' && c <= '9') memcpy(glyph, digits[c-'0'], 5);
    else if (c >= 'A' && c <= 'Z') memcpy(glyph, letters[c-'A'], 5);
    else if (c == '.') { glyph[1] = 0x60; glyph[2] = 0x60; }
    else if (c == ':') { glyph[1] = 0x36; glyph[2] = 0x36; }
    else if (c == '>') { glyph[0] = 0x41; glyph[1] = 0x22; glyph[2] = 0x14; glyph[3] = 8; }
    else if (c == '-') for (unsigned i=0; i<5; i++) glyph[i]=8;
    memcpy(&frame[row][cell*6u], glyph, 5);
}
static void text(unsigned row, unsigned cell, const char *s)
{
    while (*s && cell < 21u) character(row, cell++, *s++);
}
static void number(unsigned row, unsigned cell, uint32_t value, unsigned width)
{
    while (width) {
        character(row, cell + --width, (char)('0' + value % 10u));
        value /= 10u;
    }
}
static void volts(unsigned row, unsigned cell, uint16_t mv)
{
    number(row, cell, mv / 1000u, 2);
    character(row, cell+2u, '.');
    number(row, cell+3u, mv % 1000u, 3);
    character(row, cell+6u, 'V');
}
static void render(const power_t *p, const power_measurement_t *m)
{
    memset(frame, 0, sizeof(frame));
    text(0,0,"DC POWER V2");
    const uint16_t target_mv = power_target_mv(p);
    text(1,1,"SET");
    if (target_mv == 5000u) text(1,6,"VBUS 5V");
    else volts(1,6,target_mv);
    text(2,1,"TRIP"); number(2,6,p->limit_ma,4); text(2,11,"MA");
    text(3,1,"POWER");
    const char *state = p->state == POWER_OFF ? "OFF" : p->state == POWER_ON ? "ON" :
                        p->state == POWER_FAULT ? "FAULT" : "WAIT";
    text(3,7,state);
    if (p->state == POWER_OFF) {
        unsigned selected_row = p->field == FIELD_POWER ? 3u : p->field == FIELD_VOLTAGE ? 1u : 2u;
        character(selected_row,0,'>');
    }
    text(4,0,"OUT");
    if (m->valid) {
        volts(4,5,m->voltage_mv);
        number(5,5,m->current_ma,4); text(5,10,"MA");
    } else text(4,5,"ADC WAIT");
    text(5,0,"LOAD");
    if (p->state == POWER_FAULT) {
        text(6,0,power_fault_name(p->fault));
        text(7,0,p->fault == FAULT_DISPLAY ? "CHECK OLED RESTART" : "SW1 CLEAR THEN OFF");
    } else if (p->state == POWER_OFF) {
        text(6,0,"SW1 SELECT"); text(7,0,"SW2 ADD SW3 SUB");
    } else {
        text(6,0,"SW2 OR SW3 STOP"); text(7,0,"TRIP IS CUT OFF");
    }
}
static bool command(const uint8_t *bytes, unsigned count)
{
    uint8_t data[17] = {0};
    if (count > 16u) return false;
    memcpy(data+1,bytes,count);
    return board_i2c_write(OLED_ADDRESS,data,(uint16_t)(count+1u),3);
}
bool display_init(void)
{
    /* SSD1306 128x64, page addressing; board OLED is I2C 0x3C. */
    static const uint8_t init[][8] = {
        {0xae,0xd5,0x80,0xa8,0x3f,0xd3,0x00,0x40},
        {0x8d,0x14,0x20,0x02,0xa1,0xc8,0xda,0x12},
        {0x81,0x7f,0xd9,0xf1,0xdb,0x40,0xa4,0xa6}
    };
    for (unsigned i=0; i<3; i++) if (!command(init[i],8)) return false;
    const uint8_t on = 0xaf;
    sending = false;
    frame_time = board_millis() - 100u;
    return command(&on,1);
}
bool display_service(const power_t *p, const power_measurement_t *m, uint32_t now)
{
    if (!sending) {
        if ((uint32_t)(now-frame_time) < 100u) return true;
        render(p,m);
        frame_time = now;
        page = column = 0;
        page_addressed = false;
        sending = true;
    }
    if (!page_addressed) {
        const uint8_t address[] = {(uint8_t)(0xb0u+page),0x00,0x10};
        if (!command(address,3)) return false;
        page_addressed = true;
    } else {
        uint8_t data[17];
        data[0] = 0x40;
        memcpy(data+1,&frame[page][column],16);
        if (!board_i2c_write(OLED_ADDRESS,data,17,3)) return false;
        if (column == 112u) {
            column = 0;
            page_addressed = false;
            if (++page == 8u) sending = false;
        } else column += 16;
    }
    return true;
}
