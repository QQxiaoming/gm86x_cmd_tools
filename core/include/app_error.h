#ifndef APP_ERROR_H
#define APP_ERROR_H

#include <stdint.h>

/* All firmware errors fit in the existing one-byte protocol fields. */
typedef uint8_t AppError;

enum {
    APP_ERROR_OK = 0x00,

#define APP_ERROR_COMMON(module, base) \
    APP_ERROR_##module##_ERROR = (base) + 0x1, \
    APP_ERROR_##module##_INVALID_PARAM = (base) + 0x2, \
    APP_ERROR_##module##_TIMEOUT = (base) + 0x3, \
    APP_ERROR_##module##_NOT_READY = (base) + 0x4, \
    APP_ERROR_##module##_NOT_IMPLEMENTED = (base) + 0x5, \
    APP_ERROR_##module##_BUSY = (base) + 0x6, \
    APP_ERROR_##module##_OUT_OF_RANGE = (base) + 0x7, \
    APP_ERROR_##module##_PROTOCOL_ERROR = (base) + 0xC, \
    APP_ERROR_##module##_NO_RESOURCE = (base) + 0xD, \
    APP_ERROR_##module##_BUFFER_TOO_SMALL = (base) + 0xE, \
    APP_ERROR_##module##_VERIFICATION_FAILED = (base) + 0xF
#define APP_ERROR_STANDARD(module, base) \
    APP_ERROR_COMMON(module, base), \
    APP_ERROR_##module##_DENIED = (base) + 0x8, \
    APP_ERROR_##module##_STATE_CONFLICT = (base) + 0x9, \
    APP_ERROR_##module##_BAD_LENGTH = (base) + 0xA, \
    APP_ERROR_##module##_BAD_COMMAND = (base) + 0xB

    APP_ERROR_STANDARD(PROTOCOL, 0x10),
    APP_ERROR_COMMON(I2C, 0x20),
    APP_ERROR_I2C_NACK = 0x28,
    APP_ERROR_I2C_OVR = 0x29,
    APP_ERROR_I2C_ARLO = 0x2A,
    APP_ERROR_I2C_BERR = 0x2B,
    APP_ERROR_STANDARD(ISP, 0x30),
    APP_ERROR_STANDARD(DE100, 0x40),
    APP_ERROR_STANDARD(POSTPROCESSOR, 0x50),
    APP_ERROR_STANDARD(IMU, 0x60),
    APP_ERROR_STANDARD(TEMPERATURE, 0x70),
    APP_ERROR_COMMON(FLASH, 0x80),
    APP_ERROR_FLASH_NEEDS_ERASE = 0x88,
    APP_ERROR_FLASH_ERASE_FAILED = 0x89,
    APP_ERROR_FLASH_PROGRAM_FAILED = 0x8A,
    APP_ERROR_FLASH_WRITE_PROTECTED = 0x8B,
    APP_ERROR_STANDARD(GIGE, 0x90),
    APP_ERROR_STANDARD(UPDATE, 0xA0),
    APP_ERROR_STANDARD(DEVICE, 0xB0)

#undef APP_ERROR_STANDARD
#undef APP_ERROR_COMMON
};

#endif
