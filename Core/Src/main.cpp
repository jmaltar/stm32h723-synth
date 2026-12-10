#include "main.h"
#include "tusb.h"
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include "synth.h"
#include "voice.h"

/* Peripheral handles */
I2S_HandleTypeDef  hi2s1;
DMA_HandleTypeDef  hdma_spi1_tx;
UART_HandleTypeDef huart4;
PCD_HandleTypeDef  hpcd_USB_OTG_HS;

// Mono samples rendered by one call of the synthesizer, i.e., by one DMA
// callback.
constexpr std::size_t block_length{16};

// The DMA buffer holds two blocks. One block is block_length stereo frames,
// i.e., 2 * block_length 16-bit values.
constexpr std::size_t half_buffer_length{2 * block_length};
constexpr std::size_t audio_buffer_length{2 * half_buffer_length};

// The MPU region that makes the audio buffer non-cacheable (see MPU_Config).
// The size of a region is a power of two, at least 32 bytes (one cache line),
// and a region starts at a multiple of its size. The buffer is aligned to the
// size of the region, so the region starts where the buffer starts, covers
// all of it and covers only whole cache lines.
constexpr std::size_t dma_region_bytes{
    std::bit_ceil(std::max(audio_buffer_length * sizeof(int16_t), std::size_t{32}))};
// Size as the MPU expects it: log2(bytes) - 1, e.g., MPU_REGION_SIZE_32B is 4.
constexpr uint8_t dma_region_size{static_cast<uint8_t>(std::countr_zero(dma_region_bytes) - 1)};
static_assert(dma_region_bytes >= audio_buffer_length * sizeof(int16_t));
static_assert(dma_region_size >= MPU_REGION_SIZE_32B && dma_region_size <= MPU_REGION_SIZE_4GB);

/* Audio buffer in AXI SRAM (RAM_D1): DMA cannot access DTCM on STM32H7 */
__attribute__((section(".dma_buffers"), aligned(dma_region_bytes)))
int16_t audio_buffer[audio_buffer_length];

// The instruction cache and the data cache are enabled unless the firmware is
// built with -DENABLE_CPU_CACHES=OFF (see CMakeLists.txt).
#ifndef ENABLE_CPU_CACHES
#define ENABLE_CPU_CACHES 1
#endif

// using SynthVoice = SimpleVoice<block_length>;
using SynthVoice = FMVoice<block_length>;
Synth<SynthVoice> synth;

/* DWT callback timing (experiment — uncomment to enable)
volatile uint32_t cb_min   = UINT32_MAX;
volatile uint32_t cb_max   = 0;
volatile uint64_t cb_total = 0;
volatile uint32_t cb_count = 0;

static void run_synth(int16_t* buf) {
    uint32_t t0 = DWT->CYCCNT;
    synth(buf);
    uint32_t elapsed = DWT->CYCCNT - t0;
    if (elapsed < cb_min) cb_min = elapsed;
    if (elapsed > cb_max) cb_max = elapsed;
    cb_total += elapsed;
    cb_count++;
}
*/

extern "C" void HAL_I2S_TxHalfCpltCallback(I2S_HandleTypeDef *hi2s) {
    synth(audio_buffer);
}

extern "C" void HAL_I2S_TxCpltCallback(I2S_HandleTypeDef *hi2s) {
    synth(audio_buffer + half_buffer_length);
}

static void midi_task(void) {
    uint8_t packet[4];
    while (tud_midi_available()) {
        if (!tud_midi_packet_read(packet)) break;

        uint8_t status = packet[1];
        uint8_t d1     = packet[2];
        uint8_t d2     = packet[3];

        switch (status & 0xF0) {
            case 0x90:
                __disable_irq();
                if (d2 == 0) synth.note_off(d1); else synth.note_on(d1, d2);
                __enable_irq();
                break;
            case 0x80:
                __disable_irq();
                synth.note_off(d1);
                __enable_irq();
                break;
            default:
                break;
        }
    }
}

/* ---- CubeMX-generated init functions ---- */

extern "C" void SystemClock_Config(void) {
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY);
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    while (!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {}

    RCC_OscInitStruct.OscillatorType      = RCC_OSCILLATORTYPE_HSI48 | RCC_OSCILLATORTYPE_HSI;
    RCC_OscInitStruct.HSIState            = RCC_HSI_DIV1;
    RCC_OscInitStruct.HSICalibrationValue = 64;
    RCC_OscInitStruct.HSI48State          = RCC_HSI48_ON;
    RCC_OscInitStruct.PLL.PLLState        = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource       = RCC_PLLSOURCE_HSI;
    RCC_OscInitStruct.PLL.PLLM            = 4;
    RCC_OscInitStruct.PLL.PLLN            = 50;
    RCC_OscInitStruct.PLL.PLLP            = 2;
    RCC_OscInitStruct.PLL.PLLQ            = 5;
    RCC_OscInitStruct.PLL.PLLR            = 2;
    RCC_OscInitStruct.PLL.PLLRGE         = RCC_PLL1VCIRANGE_3;
    RCC_OscInitStruct.PLL.PLLVCOSEL      = RCC_PLL1VCOWIDE;
    RCC_OscInitStruct.PLL.PLLFRACN       = 0;
    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) Error_Handler();

    RCC_ClkInitStruct.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK
                                     | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2
                                     | RCC_CLOCKTYPE_D3PCLK1 | RCC_CLOCKTYPE_D1PCLK1;
    RCC_ClkInitStruct.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.SYSCLKDivider  = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.AHBCLKDivider  = RCC_HCLK_DIV2;
    RCC_ClkInitStruct.APB3CLKDivider = RCC_APB3_DIV2;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV2;
    RCC_ClkInitStruct.APB2CLKDivider = RCC_APB2_DIV2;
    RCC_ClkInitStruct.APB4CLKDivider = RCC_APB4_DIV2;
    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK) Error_Handler();
}

extern "C" void PeriphCommonClock_Config(void) {
    RCC_PeriphCLKInitTypeDef PeriphClkInitStruct = {0};

    /* PLL3 for SPI1 (I2S) only — UART4 stays on APB1 */
    PeriphClkInitStruct.PeriphClockSelection         = RCC_PERIPHCLK_SPI1;
    PeriphClkInitStruct.PLL3.PLL3M                   = 4;
    PeriphClkInitStruct.PLL3.PLL3N                   = 24;
    PeriphClkInitStruct.PLL3.PLL3P                   = 5;
    PeriphClkInitStruct.PLL3.PLL3Q                   = 8;
    PeriphClkInitStruct.PLL3.PLL3R                   = 2;
    PeriphClkInitStruct.PLL3.PLL3RGE                 = RCC_PLL3VCIRANGE_3;
    PeriphClkInitStruct.PLL3.PLL3VCOSEL              = RCC_PLL3VCOWIDE;
    PeriphClkInitStruct.PLL3.PLL3FRACN               = 0;
    PeriphClkInitStruct.Spi123ClockSelection         = RCC_SPI123CLKSOURCE_PLL3;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInitStruct) != HAL_OK) Error_Handler();
}

static void MX_I2S1_Init(void) {
    hi2s1.Instance                = SPI1;
    hi2s1.Init.Mode               = I2S_MODE_MASTER_TX;
    hi2s1.Init.Standard           = I2S_STANDARD_PHILIPS;
    hi2s1.Init.DataFormat         = I2S_DATAFORMAT_16B;
    hi2s1.Init.MCLKOutput         = I2S_MCLKOUTPUT_DISABLE;
    hi2s1.Init.AudioFreq          = I2S_AUDIOFREQ_48K;
    hi2s1.Init.CPOL               = I2S_CPOL_LOW;
    hi2s1.Init.FirstBit           = I2S_FIRSTBIT_MSB;
    hi2s1.Init.WSInversion        = I2S_WS_INVERSION_DISABLE;
    hi2s1.Init.Data24BitAlignment = I2S_DATA_24BIT_ALIGNMENT_RIGHT;
    hi2s1.Init.MasterKeepIOState  = I2S_MASTER_KEEP_IO_STATE_DISABLE;
    if (HAL_I2S_Init(&hi2s1) != HAL_OK) Error_Handler();
}

static void MX_UART4_Init(void) {
    huart4.Instance            = UART4;
    huart4.Init.BaudRate       = 115200;
    huart4.Init.WordLength     = UART_WORDLENGTH_8B;
    huart4.Init.StopBits       = UART_STOPBITS_1;
    huart4.Init.Parity         = UART_PARITY_NONE;
    huart4.Init.Mode           = UART_MODE_TX_RX;
    huart4.Init.HwFlowCtl      = UART_HWCONTROL_NONE;
    huart4.Init.OverSampling   = UART_OVERSAMPLING_16;
    huart4.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
    huart4.Init.ClockPrescaler = UART_PRESCALER_DIV1;
    huart4.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
    if (HAL_UART_Init(&huart4) != HAL_OK) Error_Handler();
    if (HAL_UARTEx_SetTxFifoThreshold(&huart4, UART_TXFIFO_THRESHOLD_1_8) != HAL_OK) Error_Handler();
    if (HAL_UARTEx_SetRxFifoThreshold(&huart4, UART_RXFIFO_THRESHOLD_1_8) != HAL_OK) Error_Handler();
    if (HAL_UARTEx_DisableFifoMode(&huart4) != HAL_OK) Error_Handler();
}

static void MX_USB_OTG_HS_PCD_Init(void) {
    hpcd_USB_OTG_HS.Instance                 = USB_OTG_HS;
    hpcd_USB_OTG_HS.Init.dev_endpoints       = 9;
    hpcd_USB_OTG_HS.Init.speed               = PCD_SPEED_FULL;
    hpcd_USB_OTG_HS.Init.dma_enable          = DISABLE;
    hpcd_USB_OTG_HS.Init.phy_itface          = USB_OTG_EMBEDDED_PHY;
    hpcd_USB_OTG_HS.Init.Sof_enable          = DISABLE;
    hpcd_USB_OTG_HS.Init.low_power_enable    = DISABLE;
    hpcd_USB_OTG_HS.Init.lpm_enable          = DISABLE;
    hpcd_USB_OTG_HS.Init.vbus_sensing_enable = DISABLE;
    hpcd_USB_OTG_HS.Init.use_dedicated_ep1   = DISABLE;
    hpcd_USB_OTG_HS.Init.use_external_vbus   = DISABLE;
    if (HAL_PCD_Init(&hpcd_USB_OTG_HS) != HAL_OK) Error_Handler();
}

static void MX_DMA_Init(void) {
    __HAL_RCC_DMA1_CLK_ENABLE();
    HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream0_IRQn);
}

static void MX_GPIO_Init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
}

static void MPU_Config(void) {
    MPU_Region_InitTypeDef MPU_InitStruct = {0};
    HAL_MPU_Disable();
    MPU_InitStruct.Enable           = MPU_REGION_ENABLE;
    MPU_InitStruct.Number           = MPU_REGION_NUMBER0;
    MPU_InitStruct.BaseAddress      = 0x0;
    MPU_InitStruct.Size             = MPU_REGION_SIZE_4GB;
    MPU_InitStruct.SubRegionDisable = 0x87;
    MPU_InitStruct.TypeExtField     = MPU_TEX_LEVEL0;
    MPU_InitStruct.AccessPermission = MPU_REGION_NO_ACCESS;
    MPU_InitStruct.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
    MPU_InitStruct.IsShareable      = MPU_ACCESS_SHAREABLE;
    MPU_InitStruct.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
    MPU_InitStruct.IsBufferable     = MPU_ACCESS_NOT_BUFFERABLE;
    HAL_MPU_ConfigRegion(&MPU_InitStruct);

    /* Region 1: the audio buffer is normal memory that is not cacheable.
       The DMA reads the buffer from the AXI SRAM itself, so what the CPU
       writes to it must not stay in the data cache. A read or a write of a
       non-cacheable address never uses the data cache. Among overlapping
       regions the one with the higher number applies. */
    MPU_InitStruct.Enable           = MPU_REGION_ENABLE;
    MPU_InitStruct.Number           = MPU_REGION_NUMBER1;
    MPU_InitStruct.BaseAddress      = reinterpret_cast<uint32_t>(audio_buffer);
    MPU_InitStruct.Size             = dma_region_size;
    MPU_InitStruct.SubRegionDisable = 0x00;
    MPU_InitStruct.TypeExtField     = MPU_TEX_LEVEL1;
    MPU_InitStruct.AccessPermission = MPU_REGION_FULL_ACCESS;
    MPU_InitStruct.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
    MPU_InitStruct.IsShareable      = MPU_ACCESS_SHAREABLE;
    MPU_InitStruct.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
    MPU_InitStruct.IsBufferable     = MPU_ACCESS_NOT_BUFFERABLE;
    HAL_MPU_ConfigRegion(&MPU_InitStruct);

    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
}

extern "C" void Error_Handler(void) {
    __disable_irq();
    while (1) {}
}

/* ---- Entry point ---- */

int main(void)
{
    MPU_Config();

    /* The caches are enabled after the MPU, so that the audio buffer is
       already non-cacheable when the data cache is switched on. Both
       functions invalidate their cache before they enable it. */
#if ENABLE_CPU_CACHES
    SCB_EnableICache();
    SCB_EnableDCache();
#endif

    HAL_Init();
    SystemClock_Config();

    MX_GPIO_Init();
    MX_UART4_Init();
    PeriphCommonClock_Config();   /* PLL3 for SPI1/I2S only */

    /* DWT enable (experiment — uncomment to enable)
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
    */

    MX_DMA_Init();
    MX_I2S1_Init();
    MX_USB_OTG_HS_PCD_Init();
    tusb_init();
    HAL_I2S_Transmit_DMA(&hi2s1, reinterpret_cast<uint16_t*>(audio_buffer), audio_buffer_length);

    while (1) {
        tud_task();
        midi_task();

        /* DWT timing report (experiment — uncomment to enable)
        static uint32_t last_print = 0;
        uint32_t now = HAL_GetTick();
        if (now - last_print >= 3000) {
            last_print = now;
            __disable_irq();
            uint32_t mn = cb_min; uint32_t mx = cb_max;
            uint64_t tot = cb_total; uint32_t cnt = cb_count;
            cb_min = UINT32_MAX; cb_max = 0; cb_total = 0; cb_count = 0;
            __enable_irq();
            uint32_t avg = cnt ? (uint32_t)(tot / cnt) : 0;
            char buf[96];
            snprintf(buf, sizeof(buf),
                "cb: min=%lu avg=%lu max=%lu cycles (budget=133333, n=%lu)\r\n",
                mn, avg, mx, cnt);
            HAL_UART_Transmit(&huart4, (uint8_t*)buf, strlen(buf), HAL_MAX_DELAY);
        }
        */
    }
}
