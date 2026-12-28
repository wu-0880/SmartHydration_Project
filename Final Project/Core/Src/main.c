/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define DS3231_ADDR (0x68 << 1)
#define EEPROM_ADDR (0x57 << 1)
#define EEPROM_MAGIC 0x48594452U
#define EEPROM_PAGE_SIZE 32U
#define RC522_CS_PORT    GPIOB
#define RC522_CS_PIN     GPIO_PIN_6

#define RC522_RST_PORT   GPIOB
#define RC522_RST_PIN    GPIO_PIN_3

#define RC522_VERSION_REG  0x37
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

UART_HandleTypeDef hlpuart1;

SPI_HandleTypeDef hspi1;

TIM_HandleTypeDef htim2;
TIM_HandleTypeDef htim6;

/* USER CODE BEGIN PV */
uint8_t rfidUID[5];
uint8_t lastUID[5] = {0};
uint32_t lastRFIDCheck = 0;
uint8_t rfidCardPresent = 0;
#define TARGET_WATER       200U
#define TARGET_TIME        300U

#define OLED_WIDTH         128
#define OLED_HEIGHT        64

// HX711 腳位
#define HX_DT_PORT         GPIOA
#define HX_DT_PIN          GPIO_PIN_9

#define HX_SCK_PORT        GPIOA
#define HX_SCK_PIN         GPIO_PIN_8

// 校正砝碼重量，可依實際重量修改
#define CAL_WEIGHT         100.0f

// 重量判斷參數
#define EMPTY_WEIGHT       15.0f
#define CUP_MIN_WEIGHT     30.0f
#define STABLE_RANGE       3.0f
#define DRINK_THRESHOLD    5.0f
#define SAMPLE_COUNT       8

typedef enum
{
    IDLE,
    RUNNING,
    PAUSED,
    STATE_SUCCESS,
    STATE_FAIL
} SystemState;

SystemState state = IDLE;

// 挑戰資料
float waterAmount = 0.0f;
uint32_t remainingTime = TARGET_TIME;

// 中斷事件
volatile uint32_t timerTicks = 0;
volatile uint8_t startFlag = 0;
volatile uint8_t resetFlag = 0;

uint32_t lastTick = 0;

// UART
uint8_t rxData;
char txBuffer[128];

// OLED
uint16_t oledAddress = 0x3C << 1;
uint8_t oledReady = 0;
uint8_t oledBuffer[1024];
uint32_t lastOLED = 0;

// HX711
int32_t hxSamples[SAMPLE_COUNT];
uint8_t hxCount = 0;
uint8_t hxIndex = 0;

int32_t hxRaw = 0;
int32_t hxOffset = 0;

float hxScale = 367.5352f;
float currentWeight = 0.0f;
float previousWeight = 0.0f;

uint8_t hxTared = 0;
uint8_t hxCalibrated = 0;
uint8_t weightStable = 0;
uint8_t cupRemoved = 0;
uint8_t baselineValid = 0;

uint32_t lastHX = 0;
uint32_t lastStatus = 0;

// 蜂鳴器
typedef struct
{
    uint16_t freq;
    uint16_t duration;
} BuzzerNote;

const BuzzerNote successMelody[] =
{
    {262, 150},
    {0, 50},
    {330, 150},
    {0, 50},
    {392, 150},
    {0, 50},
    {523, 400}
};

const BuzzerNote failMelody[] =
{
    {800, 300},
    {0, 200},
    {800, 300},
    {0, 200},
    {800, 300}
};

const BuzzerNote *activeMelody = NULL;

uint8_t melodyLength = 0;
uint8_t melodyIndex = 0;
uint8_t buzzerPlaying = 0;

uint32_t noteStartTime = 0;

const uint8_t user1UID[4] = {0x43, 0x58, 0xA5, 0x36};
const uint8_t user2UID[4] = {0xCD, 0xC8, 0x50, 0x06};

uint8_t currentUser = 0;

float userTotalWater[2] = {0};
char userLastDrink[2][24] = {0};
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_LPUART1_UART_Init(void);
static void MX_TIM6_Init(void);
static void MX_TIM2_Init(void);
static void MX_SPI1_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
uint8_t RTC_BCDToDec(uint8_t val)
{
    return ((val >> 4) * 10) + (val & 0x0F);
}
uint8_t RTC_DecToBCD(uint8_t val)
{
    return ((val / 10) << 4) | (val % 10);
}

void RTC_SetTime(uint8_t year,
                 uint8_t month,
                 uint8_t day,
                 uint8_t hour,
                 uint8_t min,
                 uint8_t sec)
{
    uint8_t data[7];

    data[0] = RTC_DecToBCD(sec);
    data[1] = RTC_DecToBCD(min);
    data[2] = RTC_DecToBCD(hour);
    data[3] = 2;
    data[4] = RTC_DecToBCD(day);
    data[5] = RTC_DecToBCD(month);
    data[6] = RTC_DecToBCD(year);

    const char *msg;

    if (HAL_I2C_Mem_Write(
        &hi2c1,
        DS3231_ADDR,
        0x00,
        I2C_MEMADD_SIZE_8BIT,
        data,
        7,
        100) == HAL_OK)
    {
        msg = "RTC SET OK\r\n";
    }
    else
    {
        msg = "RTC SET FAILED\r\n";
    }

    HAL_UART_Transmit(
        &hlpuart1,
        (uint8_t *)msg,
        strlen(msg),
        100);
}
void RTC_ReadTime(void)
{
    uint8_t data[7];
    uint8_t sec, min, hour;
    uint8_t day, month, year;
    char msg[80];

    if (HAL_I2C_Mem_Read(
        &hi2c1,
        DS3231_ADDR,
        0x00,
        I2C_MEMADD_SIZE_8BIT,
        data,
        7,
        100) == HAL_OK)
    {
        sec   = RTC_BCDToDec(data[0] & 0x7F);
        min   = RTC_BCDToDec(data[1] & 0x7F);

        if (data[2] & 0x40)
        {
            hour = RTC_BCDToDec(data[2] & 0x1F) % 12;
            if (data[2] & 0x20)
                hour += 12;
        }
        else
        {
            hour = RTC_BCDToDec(data[2] & 0x3F);
        }

        day   = RTC_BCDToDec(data[4] & 0x3F);
        month = RTC_BCDToDec(data[5] & 0x1F);
        year  = RTC_BCDToDec(data[6]);

        snprintf(msg, sizeof(msg),
            "RTC: 20%02u/%02u/%02u %02u:%02u:%02u\r\n",
            year, month, day, hour, min, sec);

        HAL_UART_Transmit(
            &hlpuart1,
            (uint8_t *)msg,
            strlen(msg),
            100);
    }
    else
    {
        const char *err = "RTC READ FAILED\r\n";

        HAL_UART_Transmit(
            &hlpuart1,
            (uint8_t *)err,
            strlen(err),
            100);
    }
}
void RTC_Test(void)
{
    const char *msg;

    if (HAL_I2C_IsDeviceReady(
        &hi2c1,
        DS3231_ADDR,
        3,
        100) == HAL_OK)
    {
        msg = "RTC READY\r\n";
    }
    else
    {
        msg = "RTC NOT FOUND\r\n";
    }

    HAL_UART_Transmit(
        &hlpuart1,
        (uint8_t *)msg,
        strlen(msg),
        100);
}

// ========================================
// 1. UART
// ========================================

void UART_Send(const char *message)
{
    HAL_UART_Transmit(
        &hlpuart1,
        (uint8_t *)message,
        strlen(message),
        100
    );
}
// ========================================
// EEPROM 永久儲存飲水紀錄
// ========================================

typedef struct
{
    uint32_t magic;
    float totalWater[2];
    char lastDrink[2][24];
} EEPROM_Record;


// EEPROM 寫入
uint8_t EEPROM_Write(uint16_t address,
                     uint8_t *data,
                     uint16_t size)
{
    while (size > 0)
    {
        uint16_t chunk =
            EEPROM_PAGE_SIZE -
            (address % EEPROM_PAGE_SIZE);

        if (chunk > size)
            chunk = size;

        if (HAL_I2C_Mem_Write(
                &hi2c1,
                EEPROM_ADDR,
                address,
                I2C_MEMADD_SIZE_16BIT,
                data,
                chunk,
                100) != HAL_OK)
        {
            return 0;
        }

        // 等待 EEPROM 完成內部寫入
        HAL_Delay(10);

        address += chunk;
        data += chunk;
        size -= chunk;
    }

    return 1;
}


// EEPROM 讀取
uint8_t EEPROM_Read(uint16_t address,
                    uint8_t *data,
                    uint16_t size)
{
    return HAL_I2C_Mem_Read(
        &hi2c1,
        EEPROM_ADDR,
        address,
        I2C_MEMADD_SIZE_16BIT,
        data,
        size,
        100) == HAL_OK;
}


// 保存兩位使用者的飲水紀錄
void EEPROM_SaveRecords(void)
{
    EEPROM_Record record = {0};

    record.magic = EEPROM_MAGIC;

    memcpy(record.totalWater,
           userTotalWater,
           sizeof(userTotalWater));

    memcpy(record.lastDrink,
           userLastDrink,
           sizeof(userLastDrink));

    if (EEPROM_Write(
            0x0000,
            (uint8_t *)&record,
            sizeof(record)))
    {
        UART_Send("EEPROM SAVE OK\r\n");
    }
    else
    {
        UART_Send("EEPROM SAVE FAILED\r\n");
    }
}


// 開機讀取飲水紀錄
void EEPROM_LoadRecords(void)
{
    EEPROM_Record record = {0};

    if (!EEPROM_Read(
            0x0000,
            (uint8_t *)&record,
            sizeof(record)))
    {
        UART_Send("EEPROM READ FAILED\r\n");
        return;
    }

    if (record.magic != EEPROM_MAGIC)
    {
        UART_Send("EEPROM NO RECORD\r\n");
        return;
    }

    for (uint8_t i = 0; i < 2; i++)
    {
        if (!isfinite(record.totalWater[i]) ||
            record.totalWater[i] < 0.0f ||
            record.totalWater[i] > 100000000.0f)
        {
            UART_Send("EEPROM INVALID DATA\r\n");
            return;
        }

        record.lastDrink[i][23] = '\0';
    }

    memcpy(userTotalWater,
           record.totalWater,
           sizeof(userTotalWater));

    memcpy(userLastDrink,
           record.lastDrink,
           sizeof(userLastDrink));

    UART_Send("EEPROM LOAD OK\r\n");
}
const char *Get_StateName(void)
{
    switch (state)
    {
        case IDLE:          return "READY";
        case RUNNING:       return "RUNNING";
        case PAUSED:        return "PAUSED";
        case STATE_SUCCESS: return "SUCCESS";
        case STATE_FAIL:    return "FAIL";
        default:            return "ERROR";
    }
}


// ========================================
// 2. OLED 字型及驅動
// ========================================

// 5x7 字型：數字 0~9
static const uint8_t fontNum[10][5] =
{
    {0x3E,0x51,0x49,0x45,0x3E},
    {0x00,0x42,0x7F,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46},
    {0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10},
    {0x27,0x45,0x45,0x45,0x39},
    {0x3C,0x4A,0x49,0x49,0x30},
    {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},
    {0x06,0x49,0x49,0x29,0x1E}
};

// 5x7 字型：英文 A~Z
static const uint8_t fontABC[26][5] =
{
    {0x7E,0x11,0x11,0x11,0x7E},
    {0x7F,0x49,0x49,0x49,0x36},
    {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C},
    {0x7F,0x49,0x49,0x49,0x41},
    {0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A},
    {0x7F,0x08,0x08,0x08,0x7F},
    {0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01},
    {0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F},
    {0x7F,0x04,0x08,0x10,0x7F},
    {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},
    {0x3E,0x41,0x51,0x21,0x5E},
    {0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31},
    {0x01,0x01,0x7F,0x01,0x01},
    {0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F},
    {0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07},
    {0x61,0x51,0x49,0x45,0x43}
};

void OLED_Command(uint8_t cmd)
{
    uint8_t data[2] = {0x00, cmd};

    HAL_I2C_Master_Transmit(
        &hi2c1,
        oledAddress,
        data,
        2,
        100
    );
}

void OLED_Clear(void)
{
    memset(oledBuffer, 0, sizeof(oledBuffer));
}


void OLED_Update(void)
{
    if (!oledReady)
        return;

    uint8_t data[129];

    data[0] = 0x40;

    for (uint8_t page = 0; page < 8; page++)
    {
        OLED_Command(0xB0 + page);
        OLED_Command(0x02);
        OLED_Command(0x10);

        memcpy(
            &data[1],
            &oledBuffer[page * 128],
            128
        );

        HAL_I2C_Master_Transmit(
            &hi2c1,
            oledAddress,
            data,
            sizeof(data),
            200
        );
    }
}

void OLED_Init(void)
{
    HAL_Delay(100);

    if (HAL_I2C_IsDeviceReady(
            &hi2c1, 0x3C << 1, 3, 50) == HAL_OK)
    {
        oledAddress = 0x3C << 1;
    }
    else if (HAL_I2C_IsDeviceReady(
            &hi2c1, 0x3D << 1, 3, 50) == HAL_OK)
    {
        oledAddress = 0x3D << 1;
    }
    else
    {
        UART_Send("OLED NOT FOUND\r\n");
        return;
    }


    const uint8_t initCmd[] =
    {
        0xAE,
        0xD5, 0x80,
        0xA8, 0x3F,
        0xD3, 0x00,
        0x40,
        0xAD, 0x8B,
        0xA1,
        0xC8,
        0xDA, 0x12,
        0x81, 0x7F,
        0xD9, 0x22,
        0xDB, 0x35,
        0xA4,
        0xA6,
        0xAF
    };


    for (uint32_t i = 0; i < sizeof(initCmd); i++)
        OLED_Command(initCmd[i]);

    oledReady = 1;

    OLED_Clear();
    OLED_Update();

    UART_Send("OLED READY\r\n");
}

void OLED_DrawPixel(int x, int y)
{
    if (x < 0 || x >= OLED_WIDTH ||
        y < 0 || y >= OLED_HEIGHT)
        return;

    oledBuffer[x + (y / 8) * OLED_WIDTH]
        |= (1U << (y % 8));
}

void OLED_DrawChar(int x, int y, char c, int size)
{
    uint8_t glyph[5] = {0};

    if (c >= 'a' && c <= 'z')
        c -= 32;

    if (c >= '0' && c <= '9')
    {
        memcpy(glyph, fontNum[c - '0'], 5);
    }
    else if (c >= 'A' && c <= 'Z')
    {
        memcpy(glyph, fontABC[c - 'A'], 5);
    }
    else if (c == ':')
    {
        glyph[2] = 0x36;
    }
    else if (c == '/')
    {
        glyph[0] = 0x20;
        glyph[1] = 0x10;
        glyph[2] = 0x08;
        glyph[3] = 0x04;
        glyph[4] = 0x02;
    }
    else if (c == '-')
    {
        memset(glyph, 0x08, 5);
    }
    else if (c == '.')
    {
        glyph[2] = 0x60;
    }
    else if (c == '!')
    {
        glyph[2] = 0x5F;
    }

    for (int col = 0; col < 5; col++)
    {
        for (int row = 0; row < 7; row++)
        {
            if (glyph[col] & (1U << row))
            {
                for (int sx = 0; sx < size; sx++)
                {
                    for (int sy = 0; sy < size; sy++)
                    {
                        OLED_DrawPixel(
                            x + col * size + sx,
                            y + row * size + sy
                        );
                    }
                }
            }
        }
    }
}

void OLED_Print(int x, int y, const char *str, int size)
{
    while (*str)
    {
        OLED_DrawChar(x, y, *str++, size);
        x += 6 * size;
    }
}

void OLED_ProgressBar(void)
{
    int width = (int)(
        waterAmount * 120.0f / TARGET_WATER
    );

    if (width > 120)
        width = 120;

    if (width < 0)
        width = 0;

    for (int x = 3; x <= 124; x++)
    {
        OLED_DrawPixel(x, 30);
        OLED_DrawPixel(x, 38);
    }

    for (int y = 30; y <= 38; y++)
    {
        OLED_DrawPixel(3, y);
        OLED_DrawPixel(124, y);
    }

    for (int x = 4; x < 4 + width; x++)
    {
        for (int y = 32; y <= 36; y++)
            OLED_DrawPixel(x, y);
    }
}

void OLED_ShowStatus(void)
{
    char text[32];

    OLED_Clear();

    if (!hxCalibrated)
    {
        OLED_Print(0, 0, "SMART HYDRATION", 1);
        OLED_Print(0, 18, "CALIBRATION", 1);

        if (!hxTared)
            OLED_Print(0, 34, "EMPTY THEN T", 1);
        else
            OLED_Print(0, 34, "100G THEN C", 1);

        OLED_Print(0, 51, "USE UART", 1);

        OLED_Update();
        return;
    }

    if (currentUser == 0)
    {
        OLED_Print(0, 0, "SCAN RFID CARD", 1);
    }
    else
    {
        snprintf(text, sizeof(text),
                 "USER %u HYDRATION",
                 (unsigned int)currentUser);

        OLED_Print(0, 0, text, 1);
    }

    snprintf(
        text,
        sizeof(text),
        "%lu/200ML",
        (unsigned long)(waterAmount + 0.5f)
    );

    OLED_Print(0, 11, text, 2);

    OLED_ProgressBar();

    snprintf(
        text,
        sizeof(text),
        "%02lu:%02lu",
        (unsigned long)(remainingTime / 60),
        (unsigned long)(remainingTime % 60)
    );

    OLED_Print(0, 44, text, 2);

    OLED_Print(74, 46, Get_StateName(), 1);

    if (HAL_GetTick() - lastHX > 1000)
        OLED_Print(74, 56, "HX ERROR", 1);
    else if (cupRemoved)
        OLED_Print(74, 56, "NO CUP", 1);

    OLED_Update();
}


// ========================================
// 3. HX711 重量讀取
// ========================================

void Delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;

    uint32_t cycles =
        us * (SystemCoreClock / 1000000U);

    while ((uint32_t)(DWT->CYCCNT - start) < cycles)
    {
    }
}

void HX711_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;

    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    HAL_GPIO_WritePin(
        HX_SCK_PORT,
        HX_SCK_PIN,
        GPIO_PIN_RESET
    );
}


uint8_t HX711_Read(int32_t *result)
{
    uint32_t data = 0;

    // SCK 保持低電位
    GPIOA->BSRR = (uint32_t)GPIO_PIN_8 << 16;

    // 等待 HX711 資料準備完成
    if (GPIOA->IDR & GPIO_PIN_9)
        return 0;

    uint32_t primask = __get_PRIMASK();

    __disable_irq();

    Delay_us(2);

    // 讀取 24-bit 資料
    for (int i = 0; i < 24; i++)
    {
        GPIOA->BSRR = GPIO_PIN_8;

        Delay_us(2);

        data <<= 1;

        if (GPIOA->IDR & GPIO_PIN_9)
        {
            data |= 1U;
        }

        GPIOA->BSRR =
            (uint32_t)GPIO_PIN_8 << 16;

        Delay_us(2);
    }

    // 第 25 個脈波
    // Channel A，Gain 128
    GPIOA->BSRR = GPIO_PIN_8;

    Delay_us(2);

    GPIOA->BSRR =
        (uint32_t)GPIO_PIN_8 << 16;

    Delay_us(2);

    // 正常情況下 DT 應回到高電位
    uint8_t dtAfter =
        (GPIOA->IDR & GPIO_PIN_9) ? 1 : 0;

    __set_PRIMASK(primask);

    if (dtAfter == 0)
    {
        return 0;
    }

    // 24-bit 有號數轉換
    if (data & 0x800000U)
        *result = (int32_t)data - 16777216;
    else
        *result = (int32_t)data;

    return 1;
}


void HX711_Update(void)
{
    int32_t raw;

    if (!HX711_Read(&raw))
        return;

    lastHX = HAL_GetTick();

    hxSamples[hxIndex] = raw;

    hxIndex = (hxIndex + 1) % SAMPLE_COUNT;

    if (hxCount < SAMPLE_COUNT)
        hxCount++;

    int64_t sum = 0;

    int32_t minRaw = hxSamples[0];
    int32_t maxRaw = hxSamples[0];

    for (int i = 0; i < hxCount; i++)
    {
        sum += hxSamples[i];

        if (hxSamples[i] < minRaw)
            minRaw = hxSamples[i];

        if (hxSamples[i] > maxRaw)
            maxRaw = hxSamples[i];
    }

    hxRaw = (int32_t)(sum / hxCount);

    if (hxCalibrated)
    {
        currentWeight =
            (float)(hxRaw - hxOffset) / hxScale;

        if (currentWeight < 0.0f)
            currentWeight = 0.0f;

        float spread =
            (float)(maxRaw - minRaw) / hxScale;

        if (spread < 0.0f)
            spread = -spread;

        weightStable =
            (hxCount == SAMPLE_COUNT &&
             spread <= STABLE_RANGE);
    }
    else
    {
        weightStable = 0;
    }
}

void HX711_AutoCalibrate(void)
{
    uint32_t start = HAL_GetTick();

    hxCalibrated = 0;
    hxCount = 0;
    hxIndex = 0;

    UART_Send("AUTO TARE START\r\n");

    // 開機後等待感測器穩定
    while (HAL_GetTick() - start < 3000)
    {
        HX711_Update();
        HAL_Delay(10);
    }

    // 確認取得足夠的重量資料
    if (hxCount < SAMPLE_COUNT ||
        HAL_GetTick() - lastHX > 1000)
    {
        UART_Send("HX711 NOT READY\r\n");
        return;
    }

    // 記錄開機時的空載基準
    hxOffset = hxRaw;

    // 使用實測校正係數
    hxScale = 367.5352f;

    hxTared = 1;
    hxCalibrated = 1;

    currentWeight = 0.0f;
    previousWeight = 0.0f;

    baselineValid = 0;
    weightStable = 0;

    UART_Send("AUTO CALIBRATION OK\r\n");
}


// ========================================
// 4. HX711 歸零與校正
// ========================================

void HX711_Tare(void)
{
    if (state != IDLE)
    {
        UART_Send("RESET FIRST\r\n");
        return;
    }

    if (hxCount < SAMPLE_COUNT ||
        HAL_GetTick() - lastHX > 1000)
    {
        UART_Send("HX711 NOT READY\r\n");
        return;
    }

    hxOffset = hxRaw;

    hxTared = 1;
    hxCalibrated = 0;
    hxScale = 0.0f;

    weightStable = 0;
    baselineValid = 0;

    UART_Send("TARE COMPLETE\r\n");
    UART_Send("PLACE 100G THEN SEND C\r\n");
}

void HX711_Calibrate(void)
{
    if (state != IDLE)
    {
        UART_Send("RESET FIRST\r\n");
        return;
    }

    if (!hxTared ||
        hxCount < SAMPLE_COUNT ||
        HAL_GetTick() - lastHX > 1000)
    {
        UART_Send("TARE FIRST\r\n");
        return;
    }

    float difference = (float)(hxRaw - hxOffset);

    if (difference > -100.0f &&
        difference < 100.0f)
    {
        UART_Send("CALIBRATION FAILED\r\n");
        UART_Send("CHECK LOAD CELL\r\n");
        return;
    }

    hxScale = difference / CAL_WEIGHT;

    hxCalibrated = 1;
    baselineValid = 0;

    currentWeight = CAL_WEIGHT;

    snprintf(
        txBuffer,
        sizeof(txBuffer),
        "CALIBRATION OK SCALE X1000:%ld\r\n",
        (long)(hxScale * 1000.0f)
    );

    UART_Send(txBuffer);

    UART_Send("REMOVE CAL WEIGHT\r\n");
    UART_Send("PLACE CUP AND PRESS START\r\n");
}


// ========================================
// 5. 蜂鳴器 TIM2_CH3 / PB10
// ========================================

void Buzzer_Stop(void)
{
    __HAL_TIM_SET_COMPARE(
        &htim2,
        TIM_CHANNEL_3,
        0
    );

    HAL_TIM_GenerateEvent(
        &htim2,
        TIM_EVENTSOURCE_UPDATE
    );
}

void Buzzer_SetFrequency(uint32_t freq)
{
    if (freq == 0)
    {
        Buzzer_Stop();
        return;
    }

    // TIM2 Clock 170 MHz / (169+1) = 1 MHz
    uint32_t arr = (1000000U / freq) - 1U;

    __HAL_TIM_SET_AUTORELOAD(&htim2, arr);

    __HAL_TIM_SET_COMPARE(
        &htim2,
        TIM_CHANNEL_3,
        (arr + 1U) / 2U
    );

    __HAL_TIM_SET_COUNTER(&htim2, 0);

    HAL_TIM_GenerateEvent(
        &htim2,
        TIM_EVENTSOURCE_UPDATE
    );
}

void Buzzer_StartMelody(
    const BuzzerNote *melody,
    uint8_t length)
{
    activeMelody = melody;
    melodyLength = length;
    melodyIndex = 0;

    buzzerPlaying = 1;
    noteStartTime = HAL_GetTick();

    Buzzer_SetFrequency(activeMelody[0].freq);
}

void Buzzer_PlaySuccess(void)
{
    Buzzer_StartMelody(
        successMelody,
        sizeof(successMelody) /
        sizeof(successMelody[0])
    );
}

void Buzzer_PlayFail(void)
{
    Buzzer_StartMelody(
        failMelody,
        sizeof(failMelody) /
        sizeof(failMelody[0])
    );
}

void Buzzer_Update(void)
{
    if (!buzzerPlaying)
        return;

    if (HAL_GetTick() - noteStartTime
        >= activeMelody[melodyIndex].duration)
    {
        melodyIndex++;

        if (melodyIndex >= melodyLength)
        {
            buzzerPlaying = 0;
            Buzzer_Stop();
            return;
        }

        noteStartTime = HAL_GetTick();

        Buzzer_SetFrequency(
            activeMelody[melodyIndex].freq
        );
    }
}


// ========================================
// 6. UART 顯示目前狀態
// ========================================

void Show_Status(void)
{
    if (!hxCalibrated)
    {
        snprintf(
            txBuffer,
            sizeof(txBuffer),
			"RAW:%ld TARE:%u DT:%u COUNT:%u AGE:%lu\r\n",
			(long)hxRaw,
			hxTared,
			(unsigned int)HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_9),
			(unsigned int)hxCount,
			(unsigned long)(HAL_GetTick() - lastHX)        );
    }
    else
    {
        snprintf(
            txBuffer,
            sizeof(txBuffer),
            "WEIGHT:%ldg WATER:%lu/%lumL TIME:%lus %s\r\n",
            (long)(currentWeight + 0.5f),
            (unsigned long)(waterAmount + 0.5f),
            (unsigned long)TARGET_WATER,
            (unsigned long)remainingTime,
            Get_StateName()
        );
    }

    UART_Send(txBuffer);
}


// ========================================
// 7. 挑戰開始、暫停及重設
// ========================================

void Reset_Challenge(void)
{
	currentUser = 0;
    state = IDLE;

    waterAmount = 0.0f;
    remainingTime = TARGET_TIME;

    cupRemoved = 0;
    baselineValid = 0;

    buzzerPlaying = 0;
    Buzzer_Stop();

    lastTick = timerTicks;

    // 保留 HX711 校正係數
    UART_Send("RESET\r\n");
    RTC_ReadTime();
    Show_Status();
    OLED_ShowStatus();
}

void Start_TimerInterval(void)
{
    // 重新開始完整的一秒計時
    uint32_t primask = __get_PRIMASK();

    __disable_irq();

    __HAL_TIM_SET_COUNTER(&htim6, 0);
    __HAL_TIM_CLEAR_FLAG(&htim6, TIM_FLAG_UPDATE);

    lastTick = timerTicks;

    __set_PRIMASK(primask);
}

void Start_Challenge(void)
{
	if (currentUser == 0)
	{
	    UART_Send("SCAN RFID CARD FIRST\r\n");
	    return;
	}
    if (!hxCalibrated)
    {
        UART_Send("CALIBRATE HX711 FIRST\r\n");
        return;
    }

    if (state == IDLE)
    {
        if (!weightStable ||
            currentWeight < CUP_MIN_WEIGHT ||
            HAL_GetTick() - lastHX > 1000)
        {
            UART_Send("PLACE CUP AND WAIT\r\n");
            return;
        }

        previousWeight = currentWeight;

        baselineValid = 1;
        cupRemoved = 0;

        state = RUNNING;

        Start_TimerInterval();

        UART_Send("START\r\n");
    }
    else if (state == RUNNING)
    {
        state = PAUSED;
        baselineValid = 0;

        UART_Send("PAUSE\r\n");
    }
    else if (state == PAUSED)
    {
        // 暫停期間的重量變化不計入
        baselineValid = 0;

        state = RUNNING;

        Start_TimerInterval();

        UART_Send("RESUME\r\n");
    }

    OLED_ShowStatus();
}


// ========================================
// 8. 倒數計時
// ========================================

void Update_Timer(void)
{
    uint32_t now = timerTicks;

    if (state != RUNNING)
    {
        lastTick = now;
        return;
    }

    uint32_t elapsed = now - lastTick;

    if (elapsed > 0)
    {
        lastTick = now;

        if (remainingTime > elapsed)
            remainingTime -= elapsed;
        else
            remainingTime = 0;
    }
}


// ========================================
// 9. 實際飲水量計算
// ========================================

void Record_UserDrink(float amount)
{
    if (currentUser < 1 || currentUser > 2)
        return;

    uint8_t index = currentUser - 1;
    uint8_t data[7];
    char msg[100];

    /* 累積個人飲水量 */
    userTotalWater[index] += amount;

    /* 讀取 DS3231 RTC 時間 */
    if (HAL_I2C_Mem_Read(
            &hi2c1,
            DS3231_ADDR,
            0x00,
            I2C_MEMADD_SIZE_8BIT,
            data,
            7,
            100) == HAL_OK)
    {
        uint8_t sec =
            RTC_BCDToDec(data[0] & 0x7F);

        uint8_t min =
            RTC_BCDToDec(data[1] & 0x7F);

        uint8_t hour;

        if (data[2] & 0x40)
        {
            hour =
                RTC_BCDToDec(data[2] & 0x1F) % 12;

            if (data[2] & 0x20)
                hour += 12;
        }
        else
        {
            hour =
                RTC_BCDToDec(data[2] & 0x3F);
        }

        uint8_t day =
            RTC_BCDToDec(data[4] & 0x3F);

        uint8_t month =
            RTC_BCDToDec(data[5] & 0x1F);

        uint8_t year =
            RTC_BCDToDec(data[6]);

        snprintf(userLastDrink[index],
                 sizeof(userLastDrink[index]),
                 "20%02u/%02u/%02u %02u:%02u:%02u",
                 (unsigned int)year,
                 (unsigned int)month,
                 (unsigned int)day,
                 (unsigned int)hour,
                 (unsigned int)min,
                 (unsigned int)sec);
    }
    else
    {
        strcpy(userLastDrink[index], "RTC ERROR");
    }

    snprintf(msg, sizeof(msg),
             "USER %u TOTAL: %lumL\r\n"
             "LAST DRINK: %s\r\n",
             (unsigned int)currentUser,
             (unsigned long)
                 (userTotalWater[index] + 0.5f),
             userLastDrink[index]);

    UART_Send(msg);

    // 將個人飲水紀錄保存至 EEPROM
    EEPROM_SaveRecords();
}


void Update_Water(void)
{
    if (state != RUNNING ||
        !hxCalibrated ||
        !weightStable ||
        HAL_GetTick() - lastHX > 1000)
    {
        return;
    }

    // 重量接近零：水杯被拿走
    if (currentWeight < EMPTY_WEIGHT)
    {
        cupRemoved = 1;
        return;
    }

    // 避免取杯過程中的不完整重量
    if (currentWeight < CUP_MIN_WEIGHT)
        return;

    // 開始或暫停恢復後建立基準
    if (!baselineValid)
    {
        previousWeight = currentWeight;

        baselineValid = 1;
        cupRemoved = 0;

        return;
    }

    // 尚未拿起杯子
    if (!cupRemoved)
    {
        // 原地補水時更新重量基準
        if (currentWeight >
            previousWeight + DRINK_THRESHOLD)
        {
            previousWeight = currentWeight;
        }

        return;
    }

    // 水杯已放回且重量穩定
    float difference =
        previousWeight - currentWeight;

    if (difference >= DRINK_THRESHOLD)
    {
        // 水 1g 約等於 1mL
        waterAmount += difference;
        Record_UserDrink(difference);
        snprintf(
            txBuffer,
            sizeof(txBuffer),
            "DRINK:%lumL TOTAL:%lumL\r\n",
            (unsigned long)(difference + 0.5f),
            (unsigned long)(waterAmount + 0.5f)
        );

        UART_Send(txBuffer);
    }
    else if (difference <= -DRINK_THRESHOLD)
    {
        // 重量增加：視為補水
        UART_Send("REFILL\r\n");
    }

    // 忽略微小的重量差
    if (difference >= DRINK_THRESHOLD ||
        difference <= -DRINK_THRESHOLD)
    {
        previousWeight = currentWeight;
    }

    cupRemoved = 0;
}


// ========================================
// 10. 成功／失敗判斷
// ========================================

void Check_Result(void)
{
    if (state != RUNNING)
        return;

    if (waterAmount >= TARGET_WATER)
    {
        state = STATE_SUCCESS;

        UART_Send("SUCCESS\r\n");

        OLED_ShowStatus();

        Buzzer_PlaySuccess();
    }
    else if (remainingTime == 0)
    {
        state = STATE_FAIL;

        UART_Send("FAIL\r\n");

        OLED_ShowStatus();

        Buzzer_PlayFail();
    }
}

// ========================================
// 11. UART 指令
// ========================================

void Show_UserRecords(void)
{
    char msg[100];

    UART_Send("\r\nUSER RECORDS\r\n");
    UART_Send("----------------------\r\n");

    for (uint8_t i = 0; i < 2; i++)
    {
        snprintf(msg, sizeof(msg),
                 "USER %u\r\n"
                 "TOTAL: %lumL\r\n"
                 "LAST: %s\r\n",
                 (unsigned int)(i + 1),
                 (unsigned long)
                     (userTotalWater[i] + 0.5f),
                 userLastDrink[i][0] != '\0'
                     ? userLastDrink[i]
                     : "NO RECORD");

        UART_Send(msg);
        UART_Send("----------------------\r\n");
    }
}

void Process_UART(void)
{
    if (HAL_UART_Receive(
            &hlpuart1,
            &rxData,
            1,
            1) != HAL_OK)
    {
        return;
    }
    UART_Send("KEY RECEIVED\r\n");
    switch (rxData)
    {
        case 'S':
        case 's':
            Start_Challenge();
            break;

        case 'R':
        case 'r':
            Reset_Challenge();
            break;

        case 'T':
        case 't':
            HX711_Tare();
            break;

        case 'C':
        case 'c':
            HX711_Calibrate();
            break;

        case 'P':
        case 'p':
            Show_Status();
            break;

        case 'U':
        case 'u':
            Show_UserRecords();
            break;

        default:
            break;
    }
}
void Report_OnChange(void)
{
    static float lastWater = -1.0f;
    static int lastState = -1;

    if (fabsf((float)waterAmount - lastWater) >= 5.0f
        || (int)state != lastState)
    {
        RTC_ReadTime();
        Show_Status();

        lastWater = (float)waterAmount;
        lastState = (int)state;
    }
}

// ========================================
// RFID RC522 通訊測試
// ========================================

// 讀取 RC522 暫存器
uint8_t RC522_ReadReg(uint8_t reg)
{
    uint8_t tx[2];
    uint8_t rx[2] = {0};

    tx[0] = ((reg << 1) & 0x7E) | 0x80;
    tx[1] = 0x00;

    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6,
                      GPIO_PIN_RESET);

    HAL_StatusTypeDef result =
        HAL_SPI_TransmitReceive(&hspi1,
                                tx, rx, 2, 100);

    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6,
                      GPIO_PIN_SET);

    if (result != HAL_OK)
        return 0xFF;

    return rx[1];
}
void RC522_WriteReg(uint8_t reg, uint8_t value)
{
    uint8_t tx[2];

    tx[0] = (reg << 1) & 0x7E;
    tx[1] = value;

    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6,
                      GPIO_PIN_RESET);

    HAL_SPI_Transmit(&hspi1, tx, 2, 100);

    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6,
                      GPIO_PIN_SET);
}

// RFID 硬體重置
void RC522_Reset(void)
{
    HAL_GPIO_WritePin(RC522_CS_PORT,
                      RC522_CS_PIN,
                      GPIO_PIN_SET);

    HAL_GPIO_WritePin(RC522_RST_PORT,
                      RC522_RST_PIN,
                      GPIO_PIN_RESET);

    HAL_Delay(10);

    HAL_GPIO_WritePin(RC522_RST_PORT,
                      RC522_RST_PIN,
                      GPIO_PIN_SET);

    HAL_Delay(50);
}

// RFID 通訊測試


void RC522_Test(void)
{
    char msg[100];

    RC522_Reset();
    HAL_Delay(100);

    uint8_t version = RC522_ReadReg(0x37);
    uint8_t original = RC522_ReadReg(0x2D);

    RC522_WriteReg(0x2D, 0x55);
    uint8_t test1 = RC522_ReadReg(0x2D);

    RC522_WriteReg(0x2D, 0xAA);
    uint8_t test2 = RC522_ReadReg(0x2D);

    RC522_WriteReg(0x2D, original);

    snprintf(msg, sizeof(msg),
             "VERSION: 0x%02X\r\n"
             "TEST1: 0x%02X\r\n"
             "TEST2: 0x%02X\r\n",
             (unsigned int)version,
             (unsigned int)test1,
             (unsigned int)test2);

    UART_Send(msg);
}

/* RFID 初始化 */
void RC522_Init(void)
{
    RC522_Reset();

    RC522_WriteReg(0x01, 0x0F);
    HAL_Delay(50);

    RC522_WriteReg(0x2A, 0x8D);
    RC522_WriteReg(0x2B, 0x3E);
    RC522_WriteReg(0x2C, 0x00);
    RC522_WriteReg(0x2D, 30);

    RC522_WriteReg(0x15, 0x40);
    RC522_WriteReg(0x11, 0x3D);

    /* 啟動 RFID 天線 */
    uint8_t antenna = RC522_ReadReg(0x14);
    RC522_WriteReg(0x14, antenna | 0x03);

    UART_Send("RFID INIT DONE\r\n");
}


/* RFID 資料傳送與接收 */
uint8_t RC522_Transceive(uint8_t *sendData,
                        uint8_t sendLen,
                        uint8_t *recvData,
                        uint8_t *recvLen,
                        uint8_t txBits)
{
    uint8_t irq;
    uint32_t start;

    RC522_WriteReg(0x01, 0x00);
    RC522_WriteReg(0x04, 0x7F);
    RC522_WriteReg(0x0A, 0x80);

    for (uint8_t i = 0; i < sendLen; i++)
    {
        RC522_WriteReg(0x09, sendData[i]);
    }

    RC522_WriteReg(0x0D, txBits);
    RC522_WriteReg(0x01, 0x0C);
    RC522_WriteReg(0x0D, txBits | 0x80);

    start = HAL_GetTick();

    do
    {
        irq = RC522_ReadReg(0x04);

        if (irq & 0x01)
            return 0;

        if (HAL_GetTick() - start > 30)
            return 0;

    } while (!(irq & 0x30));

    RC522_WriteReg(0x0D, txBits);

    if (RC522_ReadReg(0x06) & 0x1B)
        return 0;

    uint8_t count = RC522_ReadReg(0x0A);

    if (count == 0 || count > *recvLen)
        return 0;

    *recvLen = count;

    for (uint8_t i = 0; i < count; i++)
    {
        recvData[i] = RC522_ReadReg(0x09);
    }

    return 1;
}


/* 搜尋磁扣並讀取 UID */
uint8_t RC522_ReadUID(uint8_t *uid)
{
    uint8_t request = 0x26;
    uint8_t response[10];
    uint8_t len = sizeof(response);

    /* 搜尋 ISO14443A 磁扣 */
    if (!RC522_Transceive(&request, 1,
                          response, &len, 7))
        return 0;

    if (len != 2)
        return 0;

    /* 防碰撞指令 */
    uint8_t command[2] = {0x93, 0x20};

    len = sizeof(response);

    if (!RC522_Transceive(command, 2,
                          response, &len, 0))
        return 0;

    if (len != 5)
        return 0;

    /* UID 校驗 */
    uint8_t bcc = response[0] ^
                  response[1] ^
                  response[2] ^
                  response[3];

    if (bcc != response[4])
        return 0;

    /* 暫不支援多層 UID */
    if (response[0] == 0x88)
        return 0;

    for (uint8_t i = 0; i < 5; i++)
    {
        uid[i] = response[i];
    }

    return 1;
}



void RFID_IdentifyUser(uint8_t *uid)
{
    uint8_t newUser = 0;

    if (memcmp(uid, user1UID, 4) == 0)
    {
        newUser = 1;
    }
    else if (memcmp(uid, user2UID, 4) == 0)
    {
        newUser = 2;
    }
    else
    {
        UART_Send("UNKNOWN CARD\r\n");
        return;
    }

    if (newUser == currentUser)
        return;

    if (state != IDLE)
    {
        UART_Send("USER LOCKED - RESET FIRST\r\n");
        return;
    }

    currentUser = newUser;

    if (currentUser == 1)
    {
        UART_Send("LOGIN: USER 1\r\n");
    }
    else
    {
        UART_Send("LOGIN: USER 2\r\n");
    }

    OLED_ShowStatus();
}


/* 定期檢查磁扣 */
void RFID_Update(void)
{
    char msg[80];

    if (HAL_GetTick() - lastRFIDCheck < 300)
        return;

    lastRFIDCheck = HAL_GetTick();

    if (RC522_ReadUID(rfidUID))
    {
        uint8_t changed = 0;

        for (uint8_t i = 0; i < 4; i++)
        {
            if (rfidUID[i] != lastUID[i])
                changed = 1;
        }

        if (!rfidCardPresent || changed)
        {
            snprintf(msg, sizeof(msg),
                     "RFID UID: %02X %02X %02X %02X\r\n",
                     rfidUID[0], rfidUID[1],
                     rfidUID[2], rfidUID[3]);

            UART_Send(msg);
            RFID_IdentifyUser(rfidUID);
            for (uint8_t i = 0; i < 4; i++)
            {
                lastUID[i] = rfidUID[i];
            }
        }

        rfidCardPresent = 1;
    }
    else
    {
        rfidCardPresent = 0;
    }
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_I2C1_Init();
  MX_LPUART1_UART_Init();
  MX_TIM6_Init();
  MX_TIM2_Init();
  MX_SPI1_Init();

  /* USER CODE BEGIN 2 */

  if (HAL_I2C_IsDeviceReady(
          &hi2c1,
          EEPROM_ADDR,
          3,
          100) == HAL_OK)
  {
      UART_Send("EEPROM DETECTED\r\n");

      EEPROM_LoadRecords();
  }
  else
  {
      UART_Send("EEPROM NOT FOUND\r\n");
  }

  RC522_Init();
  HAL_UART_Transmit(
      &hlpuart1,
      (uint8_t *)"UART TEST OK\r\n",
      14,
      1000
  );
  HAL_Delay(200);
  RTC_Test();
 // RTC_SetTime(26, 12, 21, 10, 28, 0);
  // 啟動 TIM6 倒數計時
  HAL_TIM_Base_Start_IT(&htim6);

  // 啟動 TIM2 Channel 3 蜂鳴器
  HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_3);

  Buzzer_Stop();

  // 初始化 HX711
  HX711_Init();

  // 初始化 OLED
  OLED_Init();

  // 自動歸零並載入校正係數
  HX711_AutoCalibrate();

  UART_Send("\r\n");
  UART_Send("SMART HYDRATION SYSTEM\r\n");
  UART_Send("TARGET: 200ML / 300S\r\n");
  UART_Send("----------------------\r\n");
  UART_Send("T: TARE\r\n");
  UART_Send("C: CALIBRATE 100G\r\n");
  UART_Send("S: START/PAUSE\r\n");
  UART_Send("R: RESET\r\n");
  UART_Send("P: SHOW STATUS\r\n");
  UART_Send("U: USER RECORDS\r\n");
  UART_Send("----------------------\r\n");

  Reset_Challenge();
  UART_Send("POWER ON\r\n");
  RTC_ReadTime();
  Show_Status();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */

  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */

      // RESET 按鈕
      if (resetFlag)
      {
          resetFlag = 0;
          startFlag = 0;
          Reset_Challenge();
          OLED_ShowStatus();
      }

      // START 按鈕
      if (startFlag)
      {
          startFlag = 0;
          Start_Challenge();
          OLED_ShowStatus();
      }

      // 更新倒數計時
      Update_Timer();

      // 判斷是否逾時
      Check_Result();

      // HX711 實際重量讀取
      HX711_Update();

      // 計算實際飲水量
      Update_Water();

      // 判斷是否達標
      Check_Result();

      // UART 指令處理
      Process_UART();

      // 蜂鳴器更新
      Buzzer_Update();

      // 每 200ms 更新 OLED
      if (HAL_GetTick() - lastOLED >= 200)
      {
          lastOLED = HAL_GetTick();
          OLED_ShowStatus();
      }

      // 飲水量或狀態改變時才輸出
      Report_OnChange();
      RFID_Update();

    }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = RCC_PLLM_DIV4;
  RCC_OscInitStruct.PLL.PLLN = 85;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.Timing = 0x40B285C2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief LPUART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_LPUART1_UART_Init(void)
{

  /* USER CODE BEGIN LPUART1_Init 0 */

  /* USER CODE END LPUART1_Init 0 */

  /* USER CODE BEGIN LPUART1_Init 1 */

  /* USER CODE END LPUART1_Init 1 */
  hlpuart1.Instance = LPUART1;
  hlpuart1.Init.BaudRate = 115200;
  hlpuart1.Init.WordLength = UART_WORDLENGTH_8B;
  hlpuart1.Init.StopBits = UART_STOPBITS_1;
  hlpuart1.Init.Parity = UART_PARITY_NONE;
  hlpuart1.Init.Mode = UART_MODE_TX_RX;
  hlpuart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  hlpuart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  hlpuart1.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  hlpuart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&hlpuart1) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetTxFifoThreshold(&hlpuart1, UART_TXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetRxFifoThreshold(&hlpuart1, UART_RXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_DisableFifoMode(&hlpuart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN LPUART1_Init 2 */

  /* USER CODE END LPUART1_Init 2 */

}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_256;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 7;
  hspi1.Init.CRCLength = SPI_CRC_LENGTH_DATASIZE;
  hspi1.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * @brief TIM2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM2_Init(void)
{

  /* USER CODE BEGIN TIM2_Init 0 */

  /* USER CODE END TIM2_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_OC_InitTypeDef sConfigOC = {0};

  /* USER CODE BEGIN TIM2_Init 1 */

  /* USER CODE END TIM2_Init 1 */
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 169;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 999;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigOC.OCMode = TIM_OCMODE_PWM1;
  sConfigOC.Pulse = 0;
  sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
  if (HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_3) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM2_Init 2 */

  /* USER CODE END TIM2_Init 2 */
  HAL_TIM_MspPostInit(&htim2);

}

/**
  * @brief TIM6 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM6_Init(void)
{

  /* USER CODE BEGIN TIM6_Init 0 */

  /* USER CODE END TIM6_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM6_Init 1 */

  /* USER CODE END TIM6_Init 1 */
  htim6.Instance = TIM6;
  htim6.Init.Prescaler = 16999;
  htim6.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim6.Init.Period = 9999;
  htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim6) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim6, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM6_Init 2 */

  /* USER CODE END TIM6_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(HX711_SCK_GPIO_Port, HX711_SCK_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, RFID_RST_Pin|RFID_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin : HX711_SCK_Pin */
  GPIO_InitStruct.Pin = HX711_SCK_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(HX711_SCK_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : HX711_DT_Pin */
  GPIO_InitStruct.Pin = HX711_DT_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(HX711_DT_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : RFID_RST_Pin */
  GPIO_InitStruct.Pin = RFID_RST_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(RFID_RST_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : RESET_BTN_Pin START_BTN_Pin */
  GPIO_InitStruct.Pin = RESET_BTN_Pin|START_BTN_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : RFID_CS_Pin */
  GPIO_InitStruct.Pin = RFID_CS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(RFID_CS_GPIO_Port, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(EXTI4_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI4_IRQn);

  HAL_NVIC_SetPriority(EXTI9_5_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

// TIM6 每秒計時中斷
void HAL_TIM_PeriodElapsedCallback(
    TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM6)
    {
        timerTicks++;
    }
}

// START 與 RESET 按鈕中斷
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    static uint32_t lastStart = 0;
    static uint32_t lastReset = 0;

    uint32_t now = HAL_GetTick();

    // PB5：START
    if (GPIO_Pin == GPIO_PIN_5)
    {
        if (now - lastStart >= 50)
        {
            lastStart = now;
            startFlag = 1;
        }
    }

    // PB4：RESET
    if (GPIO_Pin == GPIO_PIN_4)
    {
        if (now - lastReset >= 50)
        {
            lastReset = now;
            resetFlag = 1;
        }
    }
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
