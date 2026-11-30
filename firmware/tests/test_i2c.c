#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test_i2c_bits.h"

static unsigned assertions, cases;
#define CHECK(x) do { ++assertions; if (!(x)) { \
    fprintf(stderr,"FAIL I2C %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); \
} } while (0)
#define EQ(a,b) CHECK((a)==(b))
typedef struct { uint32_t CR1, CR2, ISR, ICR, TXDR; } registers_t;
static registers_t regs;
#define I2C1 (&regs)
static bool initialized;
static uint32_t ipsr, primask, clock_ms, begin_ms;
static unsigned tick_calls, off_calls, sent_count;
static uint8_t captured_bytes[32], bytes[17];
static uint16_t expected_length;
static uint32_t expected_address;
static bool stretch, no_stop;

static uint32_t __get_IPSR(void) { return ipsr; }
static uint32_t __get_PRIMASK(void) { return primask; }
static void board_output_off(void) { ++off_calls; }
static uint32_t HAL_GetTick(void)
{
    CHECK(tick_calls < 1000u); /* Prevent an unbounded host loop on regression. */
    if (regs.CR2 & I2C_CR2_START) {
        EQ(regs.CR2 & 0xffu,expected_address<<1);
        EQ((regs.CR2>>I2C_CR2_NBYTES_Pos)&0xffu,expected_length);
        CHECK((regs.CR2 & I2C_CR2_AUTOEND)!=0u);
        if (regs.TXDR != UINT32_MAX) {
            CHECK(sent_count < sizeof(captured_bytes));
            captured_bytes[sent_count++]=(uint8_t)regs.TXDR;
            regs.TXDR=UINT32_MAX;
        }
        if (stretch) regs.ISR=0;
        else if (sent_count==expected_length) regs.ISR=no_stop?0u:I2C_ISR_STOPF;
    }
    ++tick_calls;
    /* Fast successful transfers fit within one tick. Stalls advance time. */
    if (stretch || no_stop) ++clock_ms;
    return clock_ms;
}

/* The runner extracts this function verbatim from the current production board.c. */
#include "test_i2c_production.inc"

static void reset(void)
{
    regs=(registers_t){I2C_CR1_PE,0,I2C_ISR_TXIS,0,UINT32_MAX};
    initialized=true; ipsr=primask=clock_ms=begin_ms=0;
    tick_calls=off_calls=sent_count=0;
    expected_length=17; expected_address=0x3c;
    stretch=no_stop=false;
    for (unsigned i=0;i<sizeof(bytes);++i) bytes[i]=(uint8_t)(0x40u+i);
}
static void failed_and_disabled(void)
{
    EQ(off_calls,1u); EQ(regs.CR1&I2C_CR1_PE,0u); EQ(regs.CR2,0u);
    CHECK((regs.ICR&I2C_ICR_NACKCF)!=0u); CHECK((regs.ICR&I2C_ICR_STOPCF)!=0u);
}
static void test_success_17_bytes(void)
{
    reset(); CHECK(board_i2c_write(0x3c,bytes,17,3));
    EQ(sent_count,17u); EQ(memcmp(captured_bytes,bytes,17),0); EQ(off_calls,0u);
    CHECK((regs.CR1&I2C_CR1_PE)!=0u); EQ(regs.CR2,0u); EQ(regs.ICR,I2C_ICR_STOPCF);
}
static void test_nack_without_stop_immediate(void)
{
    reset(); regs.ISR=I2C_ISR_NACKF;
    CHECK(!board_i2c_write(0x3c,bytes,17,3)); failed_and_disabled();
    EQ(tick_calls,1u); EQ(sent_count,0u); EQ(clock_ms,0u);
}
static void test_bus_errors_immediate(void)
{
    const uint32_t errors[]={I2C_ISR_BERR,I2C_ISR_ARLO,I2C_ISR_OVR};
    for(unsigned i=0;i<3;++i) {
        reset(); regs.ISR=errors[i];
        CHECK(!board_i2c_write(0x3c,bytes,17,3)); failed_and_disabled(); EQ(tick_calls,1u);
    }
}
static void test_busy_immediate(void)
{
    reset(); regs.ISR=I2C_ISR_BUSY;
    CHECK(!board_i2c_write(0x3c,bytes,17,3)); failed_and_disabled(); EQ(tick_calls,0u);
}
static void test_clock_stretch_timeout(void)
{
    reset(); stretch=true; regs.ISR=0;
    CHECK(!board_i2c_write(0x3c,bytes,17,3)); failed_and_disabled();
    EQ(tick_calls,4u); EQ(clock_ms,4u); EQ(sent_count,0u);
}
static void test_timeout_bounds(void)
{
    reset(); stretch=true; regs.ISR=0;
    CHECK(!board_i2c_write(0x3c,bytes,17,0)); failed_and_disabled(); EQ(tick_calls,2u);
    reset(); stretch=true; regs.ISR=0;
    CHECK(!board_i2c_write(0x3c,bytes,17,1000)); failed_and_disabled(); EQ(tick_calls,6u);
}
static void test_timeout_wrap(void)
{
    reset(); stretch=true; regs.ISR=0; clock_ms=UINT32_MAX-1u;
    CHECK(!board_i2c_write(0x3c,bytes,17,3)); failed_and_disabled();
    EQ(tick_calls,4u); EQ(clock_ms,2u);
}
static void test_no_stop_shares_deadline(void)
{
    reset(); no_stop=true; expected_length=1;
    CHECK(!board_i2c_write(0x3c,bytes,1,3)); failed_and_disabled();
    EQ(sent_count,1u); EQ(captured_bytes[0],bytes[0]); EQ(tick_calls,4u);
}
static void test_early_stop_rejected(void)
{
    reset(); regs.ISR=I2C_ISR_STOPF;
    CHECK(!board_i2c_write(0x3c,bytes,17,3)); failed_and_disabled(); EQ(sent_count,0u);
}
static void test_error_does_not_restart_peripheral(void)
{
    reset(); regs.ISR=I2C_ISR_NACKF;
    CHECK(!board_i2c_write(0x3c,bytes,17,3)); failed_and_disabled();
    regs.ISR=I2C_ISR_TXIS; off_calls=0; tick_calls=0;
    CHECK(!board_i2c_write(0x3c,bytes,17,3)); failed_and_disabled(); EQ(tick_calls,0u);
}
static void test_call_context_rejected(void)
{
    reset(); ipsr=16;
    CHECK(!board_i2c_write(0x3c,bytes,17,3)); EQ(tick_calls,0u); EQ(regs.CR2,0u);
    reset(); primask=1;
    CHECK(!board_i2c_write(0x3c,bytes,17,3)); EQ(tick_calls,0u); EQ(regs.CR2,0u);
}
static void test_bad_arguments(void)
{
    reset(); CHECK(!board_i2c_write(0x80,bytes,17,3));
    CHECK(!board_i2c_write(0x3c,NULL,17,3)); CHECK(!board_i2c_write(0x3c,bytes,0,3));
    CHECK(!board_i2c_write(0x3c,bytes,18,3));
    initialized=false; CHECK(!board_i2c_write(0x3c,bytes,17,3));
    EQ(tick_calls,0u); EQ(regs.CR2,0u);
}
static void run(void (*test)(void),const char *name)
{ test(); ++cases; printf("PASS I2C %s\n",name); }
#define RUN(x) run(test_##x,#x)
int main(void)
{
    RUN(success_17_bytes); RUN(nack_without_stop_immediate); RUN(bus_errors_immediate);
    RUN(busy_immediate); RUN(clock_stretch_timeout); RUN(timeout_bounds); RUN(timeout_wrap);
    RUN(no_stop_shares_deadline); RUN(early_stop_rejected);
    RUN(error_does_not_restart_peripheral); RUN(call_context_rejected); RUN(bad_arguments);
    printf("PASS I2C model: %u cases, %u assertions (no hardware timing claim)\n",cases,assertions);
    return 0;
}

