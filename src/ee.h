/**
 * @file        ee.h
 * @brief       EEPROM emulation in the internal flash of an STM32, safe across a power cut.
 *
 * @author      Nima Askari (NimaLTD)
 * @website     https://nimaltd.com
 * @email       nima.askari@gmail.com
 * @github      https://www.github.com/nimaltd
 * @linkedin    https://www.linkedin.com/in/nimaltd
 * @youtube     https://www.youtube.com/@nimaltd
 * @instagram   https://instagram.com/github.nimaltd
 *
 * @copyright   (c) 2026 Nima Askari (NimaLTD)
 *              SPDX-License-Identifier: Apache-2.0
 *              See LICENSE.md in the project root for the full license text.
 *
 * @note        Not for use from an interrupt, ee_nmi() aside. With an RTOS,
 *              only from a thread once the RTOS has started.
 */

#ifndef EE_H
#define EE_H

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "main.h"
#include "osal.h"
#include "ee_version.h"
#include "ee_config.h"

/*
 * ****************************************************************************************************
 * Configuration checks
 * ****************************************************************************************************
*/

/* Checked here and never in ee_config.h. The part of that file between its
   USER CODE markers is the user's and survives every update, so a check in it
   could be edited away, and one added later would never reach it. */

/* 0 asks for the last two pages of the flash. */
#ifndef EE_ADDRESS
#error "EE_ADDRESS is not defined. Add it to ee_config.h"
#endif

/* 0 is allowed here: it tries for the mutex once and does not wait. */
#ifndef EE_TIMEOUT_MUTEX_MS
#error "EE_TIMEOUT_MUTEX_MS is not defined. Add it to ee_config.h"
#endif

#ifdef __cplusplus
extern "C"
{
#endif

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Error values returned by every function.
 */
typedef enum
{
    EE_ERR_NONE    = 0, /**< Done.                                                      */
    EE_ERR_INVALID = 1, /**< A size of 0, one over ee_capacity(), or no ee_init() yet.  */
    EE_ERR_EMPTY   = 2, /**< Nothing written yet: the data was left as it was.          */
    EE_ERR_FLASH   = 3, /**< The flash refused an erase or a write, or read back wrong. */
    EE_ERR_TIMEOUT = 4, /**< Another thread kept the flash for the whole wait.          */
    EE_ERR_MUTEX   = 5, /**< The RTOS could not create or take the mutex.               */

} ee_err_t;

/*
 * ****************************************************************************************************
 * Public function prototypes
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Take the data to keep, and find the last copy of it the flash holds.
 */
ee_err_t ee_init(void *data, size_t size);

/*****************************************************************************************************/
/**
 * @brief Copy the last copy the flash holds into the data. EE_ERR_EMPTY leaves the data as it was.
 */
ee_err_t ee_read(void);

/*****************************************************************************************************/
/**
 * @brief Keep the data as it is now. Nothing is written when it has not changed.
 */
ee_err_t ee_write(void);

/*****************************************************************************************************/
/**
 * @brief Erase both pages, forgetting every copy.
 */
ee_err_t ee_format(void);

/*****************************************************************************************************/
/**
 * @brief The most data ee_init() takes, in bytes. 0 when no two pages can be had.
 */
size_t ee_capacity(void);

/*****************************************************************************************************/
/**
 * @brief Call first in NMI_Handler, and return when true: the NMI was ee's ECC error, now cleared.
 */
bool ee_nmi(void);

#ifdef __cplusplus
}
#endif

#endif /* EE_H */
