#include "board.h"
#include "stm32f0xx_hal.h"

#define RELAY_PINS (GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_4)
#define ADC_CHANNELS 3u
#define ADC_GROUPS_PER_HALF 16u
#define ADC_HALF_LENGTH (ADC_CHANNELS * ADC_GROUPS_PER_HALF)
#define ADC_BUFFER_LENGTH (2u * ADC_HALF_LENGTH)
#define FACTORY_VREF_CAL_ADDRESS ((const uint16_t *)0x1FFFF7BAu)

static ADC_HandleTypeDef adc;
static DMA_HandleTypeDef adc_dma;
static I2C_HandleTypeDef i2c;
static volatile uint16_t adc_buffer[ADC_BUFFER_LENGTH];
static volatile board_sample_t latest_sample;
static bool initialized;
static bool watchdog_started;

void board_emergency_off(void)
{
    /* Keep this usable from a fault before normal peripheral initialization. */
    RCC->AHBENR |= RCC_AHBENR_GPIOAEN;
    (void)RCC->AHBENR;
    GPIOA->BSRR = RELAY_PINS;
    GPIOA->OTYPER &= ~(uint32_t)RELAY_PINS;
    GPIOA->MODER = (GPIOA->MODER & ~((3u << 4) | (3u << 6) | (3u << 8)))
                   | (1u << 4) | (1u << 6) | (1u << 8);
    __DSB();
}

void board_output_off(void)
{
    GPIOA->BSRR = RELAY_PINS;
}

static bool clock_init(void)
{
    RCC_OscInitTypeDef oscillator = {0};
    RCC_ClkInitTypeDef clock = {0};
    RCC_PeriphCLKInitTypeDef peripheral = {0};

    oscillator.OscillatorType = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_HSI14
                                | RCC_OSCILLATORTYPE_LSI;
    oscillator.HSIState = RCC_HSI_ON;
    oscillator.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    oscillator.HSI14State = RCC_HSI14_ON;
    oscillator.HSI14CalibrationValue = RCC_HSI14CALIBRATION_DEFAULT;
    oscillator.LSIState = RCC_LSI_ON;
    oscillator.PLL.PLLState = RCC_PLL_ON;
    oscillator.PLL.PLLSource = RCC_PLLSOURCE_HSI;
    /* STM32F070x6 uses HSI / PREDIV, not the HSI/2 path of older F0 parts. */
    oscillator.PLL.PREDIV = RCC_PREDIV_DIV1;
    oscillator.PLL.PLLMUL = RCC_PLL_MUL6;
    if (HAL_RCC_OscConfig(&oscillator) != HAL_OK) return false;

    clock.ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_PCLK1;
    clock.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clock.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clock.APB1CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clock, FLASH_LATENCY_1) != HAL_OK) return false;
    peripheral.PeriphClockSelection = RCC_PERIPHCLK_I2C1;
    peripheral.I2c1ClockSelection = RCC_I2C1CLKSOURCE_HSI;
    return HAL_RCCEx_PeriphCLKConfig(&peripheral) == HAL_OK;
}

static void gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();

    HAL_GPIO_WritePin(GPIOA, RELAY_PINS, GPIO_PIN_SET);
    gpio.Pin = RELAY_PINS;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &gpio);

    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_0, GPIO_PIN_SET);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_1, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_1, GPIO_PIN_RESET);
    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1;
    HAL_GPIO_Init(GPIOF, &gpio);
    gpio.Pin = GPIO_PIN_1;
    HAL_GPIO_Init(GPIOA, &gpio);

    gpio.Pin = GPIO_PIN_6 | GPIO_PIN_7;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Pin = GPIO_PIN_1;
    HAL_GPIO_Init(GPIOB, &gpio);
}

static bool i2c_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    __HAL_RCC_I2C1_CLK_ENABLE();
    gpio.Pin = GPIO_PIN_9 | GPIO_PIN_10;
    gpio.Mode = GPIO_MODE_AF_OD;
    gpio.Pull = GPIO_NOPULL; /* R9/R10 are external 4.7k pull-ups. */
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = GPIO_AF4_I2C1;
    HAL_GPIO_Init(GPIOA, &gpio);

    i2c.Instance = I2C1;
    /* 100 kHz, HSI 8 MHz I2C kernel clock; same timing as the verified V2. */
    i2c.Init.Timing = 0x2000090Eu;
    i2c.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
    i2c.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    i2c.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
    i2c.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    i2c.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
    if (HAL_I2C_Init(&i2c) != HAL_OK) return false;
    if (HAL_I2CEx_ConfigAnalogFilter(&i2c, I2C_ANALOGFILTER_ENABLE) != HAL_OK) return false;
    return HAL_I2CEx_ConfigDigitalFilter(&i2c, 0) == HAL_OK;
}

static bool adc_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    ADC_ChannelConfTypeDef channel = {0};
    __HAL_RCC_ADC1_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_5;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);

    adc_dma.Instance = DMA1_Channel1;
    adc_dma.Init.Direction = DMA_PERIPH_TO_MEMORY;
    adc_dma.Init.PeriphInc = DMA_PINC_DISABLE;
    adc_dma.Init.MemInc = DMA_MINC_ENABLE;
    adc_dma.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    adc_dma.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    adc_dma.Init.Mode = DMA_CIRCULAR;
    adc_dma.Init.Priority = DMA_PRIORITY_HIGH;
    if (HAL_DMA_Init(&adc_dma) != HAL_OK) return false;

    adc.Instance = ADC1;
    __HAL_LINKDMA(&adc, DMA_Handle, adc_dma);
    adc.Init.ClockPrescaler = ADC_CLOCK_ASYNC_DIV1;
    adc.Init.Resolution = ADC_RESOLUTION_12B;
    adc.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    adc.Init.ScanConvMode = ADC_SCAN_DIRECTION_FORWARD;
    adc.Init.EOCSelection = ADC_EOC_SEQ_CONV;
    adc.Init.LowPowerAutoWait = DISABLE;
    adc.Init.LowPowerAutoPowerOff = DISABLE;
    adc.Init.ContinuousConvMode = ENABLE;
    adc.Init.DiscontinuousConvMode = DISABLE;
    adc.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    adc.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    adc.Init.DMAContinuousRequests = ENABLE;
    adc.Init.Overrun = ADC_OVR_DATA_PRESERVED;
    if (HAL_ADC_Init(&adc) != HAL_OK) return false;
    channel.Rank = ADC_RANK_CHANNEL_NUMBER;
    channel.SamplingTime = ADC_SAMPLETIME_239CYCLES_5;
    channel.Channel = ADC_CHANNEL_0;
    if (HAL_ADC_ConfigChannel(&adc, &channel) != HAL_OK) return false;
    channel.Channel = ADC_CHANNEL_5;
    if (HAL_ADC_ConfigChannel(&adc, &channel) != HAL_OK) return false;
    channel.Channel = ADC_CHANNEL_VREFINT;
    if (HAL_ADC_ConfigChannel(&adc, &channel) != HAL_OK) return false;
    if (HAL_ADCEx_Calibration_Start(&adc) != HAL_OK) return false;

    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
    HAL_NVIC_SetPriority(ADC1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(ADC1_IRQn);
    return HAL_ADC_Start_DMA(&adc, (uint32_t *)(void *)adc_buffer, ADC_BUFFER_LENGTH) == HAL_OK;
}

bool board_init(void)
{
    board_emergency_off();
    if (HAL_Init() != HAL_OK) return false;
    if (!clock_init()) return false;
    gpio_init();
    if (!i2c_init() || !adc_init()) return false;
    initialized = true;
    return true;
}

uint32_t board_millis(void) { return HAL_GetTick(); }

uint8_t board_keys_pressed(void)
{
    uint8_t result = 0;
    if ((GPIOB->IDR & GPIO_PIN_1) == 0) result |= BOARD_KEY_SET;
    if ((GPIOA->IDR & GPIO_PIN_7) == 0) result |= BOARD_KEY_ADD;
    if ((GPIOA->IDR & GPIO_PIN_6) == 0) result |= BOARD_KEY_SUB;
    return result;
}

void board_output_enable(board_rail_t rail)
{
    uint32_t pin = 0;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    board_output_off();
    if (initialized && latest_sample.fault_flags == 0u) {
        switch (rail) {
        case BOARD_RAIL_VBUS: pin = GPIO_PIN_2; break;
        case BOARD_RAIL_3V3: pin = GPIO_PIN_3; break;
        case BOARD_RAIL_1V8: pin = GPIO_PIN_4; break;
        default: break;
        }
        /* Only main may enable. The core provides break-before-make delays. */
        GPIOA->BSRR = pin << 16;
    }
    __set_PRIMASK(mask);
}

bool board_pd_voltage(uint16_t millivolts)
{
    board_output_off();
    if (!initialized || (millivolts != 5000u && millivolts != 9000u && millivolts != 12000u))
        return false;
    /* Move via 5 V while disconnected, then apply the requested final code. */
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_0, GPIO_PIN_SET);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_1, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_1, millivolts == 12000u ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_0, millivolts == 5000u ? GPIO_PIN_SET : GPIO_PIN_RESET);
    return true;
}

static void publish_half(uint32_t offset)
{
    uint32_t current = 0, voltage = 0, vref = 0;
    uint16_t peak_current = latest_sample.peak_current;
    uint16_t peak_voltage = latest_sample.peak_voltage;
    for (uint32_t i = offset; i < offset + ADC_HALF_LENGTH; i += ADC_CHANNELS) {
        uint16_t c = adc_buffer[i];
        uint16_t v = adc_buffer[i + 1u];
        current += c;
        voltage += v;
        vref += adc_buffer[i + 2u];
        if (c > peak_current) peak_current = c;
        if (v > peak_voltage) peak_voltage = v;
    }
    latest_sample.avg_current = (uint16_t)((current + ADC_GROUPS_PER_HALF / 2u) / ADC_GROUPS_PER_HALF);
    latest_sample.avg_voltage = (uint16_t)((voltage + ADC_GROUPS_PER_HALF / 2u) / ADC_GROUPS_PER_HALF);
    latest_sample.avg_vref = (uint16_t)((vref + ADC_GROUPS_PER_HALF / 2u) / ADC_GROUPS_PER_HALF);
    latest_sample.peak_current = peak_current;
    latest_sample.peak_voltage = peak_voltage;
    latest_sample.timestamp_ms = HAL_GetTick();
    latest_sample.sequence++;
}

bool board_sample_snapshot(board_sample_t *sample)
{
    if (sample == 0) return false;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    *sample = latest_sample;
    latest_sample.peak_current = 0;
    latest_sample.peak_voltage = 0;
    __set_PRIMASK(mask);
    return sample->sequence != 0u;
}

uint16_t board_vref_cal(void) { return *FACTORY_VREF_CAL_ADDRESS; }

bool board_i2c_write(uint8_t addr7, const uint8_t *data, uint16_t length, uint32_t timeout_ms)
{
    if (!initialized || data == 0 || length == 0u || length > 17u || addr7 > 0x7Fu ||
        __get_IPSR() != 0u || __get_PRIMASK() != 0u)
        return false;
    if (timeout_ms == 0u) timeout_ms = 1u;
    if (timeout_ms > 5u) timeout_ms = 5u;
    /* HAL's polling NACK recovery can wait another fixed 25ms for STOP.
     * This single-master write uses one deadline, including errors and STOP.
     * Keep HAL for initialization; no HAL transfer is active concurrently. */
    const uint32_t clear = I2C_ICR_STOPCF | I2C_ICR_NACKCF | I2C_ICR_BERRCF
                           | I2C_ICR_ARLOCF | I2C_ICR_OVRCF;
    uint32_t start;
    uint16_t sent = 0;
    if ((I2C1->CR1 & I2C_CR1_PE) == 0u || (I2C1->ISR & I2C_ISR_BUSY) != 0u)
        goto failure;
    I2C1->ICR = clear;
    start = HAL_GetTick();
    I2C1->CR2 = ((uint32_t)addr7 << 1) | ((uint32_t)length << I2C_CR2_NBYTES_Pos)
                | I2C_CR2_AUTOEND | I2C_CR2_START;
    for (;;) {
        uint32_t status = I2C1->ISR;
        if ((status & (I2C_ISR_NACKF | I2C_ISR_BERR | I2C_ISR_ARLO | I2C_ISR_OVR)) != 0u)
            goto failure;
        if ((uint32_t)(HAL_GetTick() - start) >= timeout_ms) goto failure;
        if ((status & I2C_ISR_STOPF) != 0u) {
            if (sent != length) goto failure;
            I2C1->ICR = I2C_ICR_STOPCF;
            I2C1->CR2 = 0;
            return true;
        }
        if ((status & I2C_ISR_TXIS) != 0u && sent < length) I2C1->TXDR = data[sent++];
    }
failure:
    /* UI latches a display fault. Recovery requires restart; no long bus reset. */
    board_output_off();
    I2C1->CR1 &= ~I2C_CR1_PE;
    I2C1->ICR = clear;
    I2C1->CR2 = 0;
    return false;
}

bool board_watchdog_start(void)
{
    if (watchdog_started) return true;
    IWDG->KR = 0xCCCCu;
    IWDG->KR = 0x5555u;
    IWDG->PR = 3u; /* /32; (312 + 1) * 32 / 40kHz = 250.4 ms nominal. */
    IWDG->RLR = 312u;
    IWDG->WINR = 4095u;
    uint32_t start = HAL_GetTick();
    while (IWDG->SR != 0u) {
        if (HAL_GetTick() - start > 20u) {
            board_emergency_off();
            return false;
        }
    }
    IWDG->KR = 0xAAAAu;
    watchdog_started = true;
    return true;
}

void board_watchdog_feed(void)
{
    if (watchdog_started) IWDG->KR = 0xAAAAu;
}

void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *handle)
{
    if (handle == &adc) publish_half(0);
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *handle)
{
    if (handle == &adc) publish_half(ADC_HALF_LENGTH);
}

void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *handle)
{
    if (handle == &adc) {
        latest_sample.fault_flags |= BOARD_SAMPLE_FAULT_ADC;
        board_output_off();
    }
}

void DMA1_Channel1_IRQHandler(void)
{
    if ((DMA1->ISR & (DMA_ISR_HTIF1 | DMA_ISR_TCIF1)) == (DMA_ISR_HTIF1 | DMA_ISR_TCIF1)) {
        latest_sample.fault_flags |= BOARD_SAMPLE_FAULT_DMA_LATE;
        board_output_off();
    }
    HAL_DMA_IRQHandler(&adc_dma);
}

void ADC1_IRQHandler(void) { HAL_ADC_IRQHandler(&adc); }
void SysTick_Handler(void) { HAL_IncTick(); }

void Error_Handler(void)
{
    __disable_irq();
    board_emergency_off();
    /* Start directly even if normal startup failed before watchdog setup. */
    IWDG->KR = 0xCCCCu;
    for (;;) { __NOP(); }
}

void HardFault_Handler(void) { Error_Handler(); }
void NMI_Handler(void) { Error_Handler(); }
