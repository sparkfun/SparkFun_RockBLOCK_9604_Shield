/*
  SparkFun RockBLOCK 9604 Shield - Example11_PHT (ESP-IDF)

  Simple functions to configure and read the TE MS8607 Pressure, Humidity and Temperature (PHT) sensor
  over I2C, using the ESP-IDF I2C master driver (driver/i2c_master.h).

  The MS8607 is two sensors in one package, at two I2C addresses:
    * 0x76 : pressure and temperature (the "PT" sensor)
    * 0x40 : humidity (the "H" sensor)

  The commands, timings, CRC checks and compensation are from the MS8607 datasheet, and match the
  SparkFun PHT MS8607 Arduino Library.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define MS8607_PT_ADDRESS 0x76 // Pressure and temperature sensor
#define MS8607_H_ADDRESS 0x40  // Humidity sensor

    typedef struct
    {
        i2c_master_dev_handle_t pt; // The pressure and temperature sensor (0x76)
        i2c_master_dev_handle_t h;  // The humidity sensor (0x40)
        uint16_t prom[7];           // The pressure and temperature calibration coefficients C0 (CRC) - C6
    } ms8607_t;

    /**
     * @brief Add the MS8607 to the I2C bus, and configure it.
     *
     * Resets both sensors, reads and checks (CRC) the pressure / temperature calibration PROM,
     * and configures the humidity sensor: 12-bit resolution, heater off.
     *
     * @param bus The I2C master bus the MS8607 is on.
     * @param dev The MS8607 to initialize.
     * @return ESP_OK on success. ESP_ERR_INVALID_CRC if the PROM CRC check fails. Otherwise the I2C error.
     */
    esp_err_t ms8607_init(i2c_master_bus_handle_t bus, ms8607_t *dev);

    /**
     * @brief Measure the pressure, temperature and humidity.
     *
     * Takes about 55ms: a temperature conversion and a pressure conversion (OSR 8192, 18ms each),
     * then a 12-bit humidity conversion (16ms).
     *
     * @param dev The MS8607.
     * @param pressure_mbar The pressure in mbar (hPa). Resolution 0.01 mbar.
     * @param temperature_degC The temperature in degrees C. Resolution 0.01 degC.
     * @param humidity_rh The relative humidity in %RH. Not limited to 0 - 100 %RH.
     * @return ESP_OK on success. ESP_ERR_INVALID_CRC if the humidity CRC check fails. Otherwise the I2C error.
     */
    esp_err_t ms8607_read(ms8607_t *dev, float *pressure_mbar, float *temperature_degC, float *humidity_rh);

#ifdef __cplusplus
}
#endif
