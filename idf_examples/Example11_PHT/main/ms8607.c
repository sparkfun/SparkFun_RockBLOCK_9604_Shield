/*
  SparkFun RockBLOCK 9604 Shield - Example11_PHT (ESP-IDF)

  Simple functions to configure and read the TE MS8607 Pressure, Humidity and Temperature (PHT) sensor.
  See ms8607.h.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include "ms8607.h"

#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define MS8607_I2C_SPEED_HZ 400000 // The MS8607 supports I2C at up to 400kHz
#define MS8607_I2C_TIMEOUT_MS 100

// Pressure and temperature (PT) sensor commands
#define PT_CMD_RESET 0x1E
#define PT_CMD_CONVERT_D1_OSR_8192 0x4A // Start a pressure conversion, OSR 8192
#define PT_CMD_CONVERT_D2_OSR_8192 0x5A // Start a temperature conversion, OSR 8192
#define PT_CMD_READ_ADC 0x00
#define PT_CMD_READ_PROM 0xA0 // PROM word n is at 0xA0 + (2 * n)
#define PT_RESET_TIME_MS 3
#define PT_CONVERSION_TIME_MS 18 // OSR 8192: 17.2ms maximum

// Humidity (H) sensor commands
#define H_CMD_RESET 0xFE
#define H_CMD_MEASURE_NO_HOLD 0xF5 // Start a humidity conversion. "No hold master": read the result after the conversion time
#define H_CMD_WRITE_USER_REG 0xE6
#define H_CMD_READ_USER_REG 0xE7
#define H_RESET_TIME_MS 15
#define H_CONVERSION_TIME_MS 16 // 12-bit: 16ms maximum

// Humidity user register bits
#define H_USER_REG_RESOLUTION_MASK 0x81 // Bits 7 and 0. 0x00 = 12-bit
#define H_USER_REG_RESOLUTION_12B 0x00
#define H_USER_REG_HEATER_MASK 0x04 // Bit 2. 1 = heater on

static void ms8607_delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

// Send a single command byte
static esp_err_t ms8607_command(i2c_master_dev_handle_t dev, uint8_t cmd)
{
    return i2c_master_transmit(dev, &cmd, 1, MS8607_I2C_TIMEOUT_MS);
}

// The PT sensor PROM CRC-4. From the MS8607 datasheet: C0 bits 15-12 hold the CRC of the 7 PROM words (and a zero word)
static bool ms8607_pt_crc_ok(const uint16_t prom[7])
{
    uint16_t n_prom[8];
    for (int i = 0; i < 7; i++)
        n_prom[i] = prom[i];
    n_prom[0] &= 0x0FFF; // Clear the CRC
    n_prom[7] = 0;

    uint16_t n_rem = 0;
    for (int cnt = 0; cnt < 16; cnt++)
    {
        if (cnt % 2 == 1)
            n_rem ^= n_prom[cnt >> 1] & 0x00FF;
        else
            n_rem ^= n_prom[cnt >> 1] >> 8;
        for (int n_bit = 8; n_bit > 0; n_bit--)
        {
            if (n_rem & 0x8000)
                n_rem = (n_rem << 1) ^ 0x3000;
            else
                n_rem <<= 1;
        }
    }
    n_rem >>= 12;
    return n_rem == (prom[0] >> 12);
}

// The H sensor CRC-8: polynomial x^8 + x^5 + x^4 + 1, calculated over the 16-bit result
static bool ms8607_h_crc_ok(uint16_t value, uint8_t crc)
{
    uint32_t polynom = 0x988000; // x^8 + x^5 + x^4 + 1, shifted
    uint32_t msb = 0x800000;
    uint32_t mask = 0xFF8000;
    uint32_t result = (uint32_t)value << 8; // Pad with zeros
    while (msb != 0x80)
    {
        if (result & msb)
            result = ((result ^ polynom) & mask) | (result & ~mask);
        msb >>= 1;
        mask >>= 1;
        polynom >>= 1;
    }
    return result == crc;
}

// Start a PT conversion, wait for it to complete, then read the 24-bit result
static esp_err_t ms8607_pt_convert(ms8607_t *dev, uint8_t cmd, uint32_t *adc)
{
    esp_err_t err = ms8607_command(dev->pt, cmd);
    if (err != ESP_OK)
        return err;
    ms8607_delay_ms(PT_CONVERSION_TIME_MS);

    uint8_t read_cmd = PT_CMD_READ_ADC;
    uint8_t buf[3];
    err = i2c_master_transmit_receive(dev->pt, &read_cmd, 1, buf, sizeof(buf), MS8607_I2C_TIMEOUT_MS);
    if (err != ESP_OK)
        return err;
    *adc = ((uint32_t)buf[0] << 16) | ((uint32_t)buf[1] << 8) | buf[2];
    return (*adc == 0) ? ESP_ERR_INVALID_RESPONSE : ESP_OK; // Zero means the conversion was not complete
}

esp_err_t ms8607_init(i2c_master_bus_handle_t bus, ms8607_t *dev)
{
    i2c_device_config_t cfg = {0};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.scl_speed_hz = MS8607_I2C_SPEED_HZ;

    cfg.device_address = MS8607_PT_ADDRESS;
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &dev->pt);
    if (err != ESP_OK)
        return err;
    cfg.device_address = MS8607_H_ADDRESS;
    err = i2c_master_bus_add_device(bus, &cfg, &dev->h);
    if (err != ESP_OK)
        return err;

    // Pressure and temperature sensor: reset, then read the calibration PROM (words 0 - 6)
    err = ms8607_command(dev->pt, PT_CMD_RESET);
    if (err != ESP_OK)
        return err;
    ms8607_delay_ms(PT_RESET_TIME_MS);

    for (int i = 0; i < 7; i++)
    {
        uint8_t cmd = PT_CMD_READ_PROM + (2 * i);
        uint8_t buf[2];
        err = i2c_master_transmit_receive(dev->pt, &cmd, 1, buf, sizeof(buf), MS8607_I2C_TIMEOUT_MS);
        if (err != ESP_OK)
            return err;
        dev->prom[i] = ((uint16_t)buf[0] << 8) | buf[1];
    }
    if (!ms8607_pt_crc_ok(dev->prom))
        return ESP_ERR_INVALID_CRC;

    // Humidity sensor: reset, then 12-bit resolution and heater off (read-modify-write the user register)
    err = ms8607_command(dev->h, H_CMD_RESET);
    if (err != ESP_OK)
        return err;
    ms8607_delay_ms(H_RESET_TIME_MS);

    uint8_t cmd = H_CMD_READ_USER_REG;
    uint8_t user_reg;
    err = i2c_master_transmit_receive(dev->h, &cmd, 1, &user_reg, 1, MS8607_I2C_TIMEOUT_MS);
    if (err != ESP_OK)
        return err;
    user_reg &= ~(H_USER_REG_RESOLUTION_MASK | H_USER_REG_HEATER_MASK); // Keep the reserved bits
    user_reg |= H_USER_REG_RESOLUTION_12B;
    uint8_t write[2] = {H_CMD_WRITE_USER_REG, user_reg};
    return i2c_master_transmit(dev->h, write, sizeof(write), MS8607_I2C_TIMEOUT_MS);
}

esp_err_t ms8607_read(ms8607_t *dev, float *pressure_mbar, float *temperature_degC, float *humidity_rh)
{
    // Pressure and temperature: D2 (temperature) then D1 (pressure) raw values
    uint32_t d2, d1;
    esp_err_t err = ms8607_pt_convert(dev, PT_CMD_CONVERT_D2_OSR_8192, &d2);
    if (err != ESP_OK)
        return err;
    err = ms8607_pt_convert(dev, PT_CMD_CONVERT_D1_OSR_8192, &d1);
    if (err != ESP_OK)
        return err;

    // First order compensation (MS8607 datasheet). C1 - C6 are prom[1] - prom[6]
    int32_t dT = (int32_t)d2 - ((int32_t)dev->prom[5] << 8);
    int32_t TEMP = 2000 + (int32_t)(((int64_t)dT * dev->prom[6]) >> 23); // 0.01 degC
    int64_t OFF = ((int64_t)dev->prom[2] << 17) + (((int64_t)dev->prom[4] * dT) >> 6);
    int64_t SENS = ((int64_t)dev->prom[1] << 16) + (((int64_t)dev->prom[3] * dT) >> 7);

    // Second order compensation
    int64_t T2, OFF2, SENS2;
    if (TEMP < 2000) // Below 20 degC
    {
        T2 = (3 * ((int64_t)dT * dT)) >> 33;
        OFF2 = 61 * ((int64_t)TEMP - 2000) * ((int64_t)TEMP - 2000) / 16;
        SENS2 = 29 * ((int64_t)TEMP - 2000) * ((int64_t)TEMP - 2000) / 16;
        if (TEMP < -1500) // Below -15 degC
        {
            OFF2 += 17 * ((int64_t)TEMP + 1500) * ((int64_t)TEMP + 1500);
            SENS2 += 9 * ((int64_t)TEMP + 1500) * ((int64_t)TEMP + 1500);
        }
    }
    else
    {
        T2 = (5 * ((int64_t)dT * dT)) >> 38;
        OFF2 = 0;
        SENS2 = 0;
    }
    OFF -= OFF2;
    SENS -= SENS2;
    int64_t P = ((((int64_t)d1 * SENS) >> 21) - OFF) >> 15; // 0.01 mbar

    *temperature_degC = ((float)TEMP - (float)T2) / 100.0f;
    *pressure_mbar = (float)P / 100.0f;

    // Humidity: start a conversion, wait, then read the 16-bit result and its CRC
    err = ms8607_command(dev->h, H_CMD_MEASURE_NO_HOLD);
    if (err != ESP_OK)
        return err;
    ms8607_delay_ms(H_CONVERSION_TIME_MS);

    uint8_t buf[3];
    err = i2c_master_receive(dev->h, buf, sizeof(buf), MS8607_I2C_TIMEOUT_MS);
    if (err != ESP_OK)
        return err;
    uint16_t adc = ((uint16_t)buf[0] << 8) | buf[1];
    if (!ms8607_h_crc_ok(adc, buf[2]))
        return ESP_ERR_INVALID_CRC;

    *humidity_rh = -6.0f + (125.0f * (float)adc / 65536.0f);
    return ESP_OK;
}
