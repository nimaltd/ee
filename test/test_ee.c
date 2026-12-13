/**
 * @file        test_ee.c
 * @brief       Host unit tests for the ee library, built on Unity.
 * @version     5.0.0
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
 * @note        Runs on a PC, not on hardware. The HAL calls land on a model of
 *              the flash that keeps the rules a real one does: nothing changes
 *              while it is locked, a step is written only where the flash is
 *              erased, never twice, and an erase has to name a real page or
 *              sector the way that family's HAL names it. The power can be cut
 *              at any erase or write, leaving it half done, and the tests then
 *              start ee again as a reset would. On the families with ECC a
 *              half written unit may also have a broken ECC, and reading it
 *              raises the NMI or the bus fault the real flash would: the
 *              tests fail if ee is not ready for it. osal is a fake the tests
 *              control, so a mutex held by another thread or refused by the
 *              RTOS is tested here too, with no RTOS at all. The same file is
 *              built once per family the stub models.
 */

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "ee.h"

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

/* Each family as the model sees it: the most flash it can have, the bytes one
   write takes, the size of its smallest erase, its error flags, and for the
   power cut test a size of data that puts about eight copies in a page. */
#if defined(TEST_FAMILY_G4)
#define FLASH_MAX           0x80000U
#define STEP                8U
#define PROGRAM_TYPE        FLASH_TYPEPROGRAM_DOUBLEWORD
#define ERASE_GRAIN         0x800U
#define STALE_ERRORS        FLASH_FLAG_ALL_ERRORS
#define CUT_SIZE            240U
#elif defined(TEST_FAMILY_H5)
#define FLASH_MAX           0x20000U
#define STEP                16U
#define PROGRAM_TYPE        FLASH_TYPEPROGRAM_QUADWORD
#define ERASE_GRAIN         0x2000U
#define STALE_ERRORS        FLASH_FLAG_ALL_ERRORS
#define CUT_SIZE            1000U
#elif defined(TEST_FAMILY_F4)
#define FLASH_MAX           0x200000U
#if (VDD_VALUE >= 2700U)
#define STEP                4U
#define PROGRAM_TYPE        FLASH_TYPEPROGRAM_WORD
#define VOLTAGE_RANGE       FLASH_VOLTAGE_RANGE_3
#else
/* Below 2.1 V, the tests' other supply, only a byte at a time. */
#define STEP                1U
#define PROGRAM_TYPE        FLASH_TYPEPROGRAM_BYTE
#define VOLTAGE_RANGE       FLASH_VOLTAGE_RANGE_1
#endif
#define ERASE_GRAIN         0x4000U
#define STALE_ERRORS        (FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR)
#define CUT_SIZE            2000U
/* The power cut test uses sectors 1 and 2, of 16 KB, rather than two of 128 KB. */
#define CUT_ADDRESS         0x08004000U
#elif defined(TEST_FAMILY_L0)
#define FLASH_MAX           0x10000U
#define STEP                4U
#define PROGRAM_TYPE        FLASH_TYPEPROGRAM_WORD
#define ERASE_GRAIN         128U
#define CUT_SIZE            20U
#define ERASED              0x00U
#else
#define FLASH_MAX           0x200000U
#define STEP                32U
#define PROGRAM_TYPE        FLASH_TYPEPROGRAM_FLASHWORD
#define ERASE_GRAIN         0x20000U
#define STALE_ERRORS        FLASH_FLAG_ALL_ERRORS_BANK1
#define CUT_SIZE            16000U
#endif

#ifndef ERASED
#define ERASED              0xFFU
#endif

/* What a double ECC error does: an NMI on a G4 or an H5, a bus fault on an
   H7, and nothing on an F4 or an L0, which the model gives no ECC. */
#if defined(TEST_FAMILY_G4) || defined(TEST_FAMILY_H5)
#define ECC_NMI
#elif defined(TEST_FAMILY_H7)
#define ECC_FAULT
#endif

#if defined(TEST_FAMILY_H5)
#define ECC_FLAGS           test_flash_regs.ECCDETR
#else
#define ECC_FLAGS           test_flash_regs.ECCR
#endif

/* As ee lays the flash out. Written here again, from the README, rather than
   taken from ee.c, so a change to the layout fails these tests. */
#define UNIT                ((STEP < 8U) ? 8U : STEP)
#define HEAD                8U
#define MAGIC               0x4545A505U
#define SIZE_LIMIT          0xFFFFU

/* What test_data_address() hands ee in place of a pointer. */
#define RAM_TOKEN           0x20000000U

#define LOG_MAX             64U
#define DATA_MAX            0x10000U

/* The erases and writes the power cut test tries, at most, per data size. */
#define CUT_TRIES           1500

/* A small size of data, for most tests. */
#define SMALL               20U

/*
 * ****************************************************************************************************
 * Global variables
 * ****************************************************************************************************
*/

FLASH_TypeDef test_flash_regs;
SCB_Type      test_scb;
SYSCFG_TypeDef test_syscfg;
uint32_t      test_flash_size    = FLASH_MAX;
uint16_t      test_flash_size_kb = (uint16_t)(FLASH_MAX / 1024U);
#if defined(TEST_ADDRESS)
uint32_t      test_ee_address    = 0U;
#endif

/* The flash, and which of its steps have a broken ECC. */
static uint8_t        flash[FLASH_MAX];
static uint8_t        broken[FLASH_MAX / STEP];
static bool           unlocked     = false;
static const uint8_t *data_given   = NULL;
static uint32_t       rng_state    = 1U;
static uint32_t       touched_low  = 0xFFFFFFFFU;
static uint32_t       touched_high = 0U;

/* What happened to it. */
static int                    ops       = 0;
static int                    programs  = 0;
static int                    erases    = 0;
static int                    faults    = 0;
static const char            *fault     = NULL;
static int                    erase_counts[FLASH_MAX / ERASE_GRAIN];
static FLASH_EraseInitTypeDef erase_log[LOG_MAX];
static uint32_t               erase_log_at[LOG_MAX];
static int                    erase_ops[LOG_MAX];

/* Double ECC errors the flash found, and NMIs it raised for them. The NMI
   can be switched off, for a flag that raises none. */
static int      ecc_errors = 0;
static int      ecc_total  = 0;
static int      nmis       = 0;
static bool     nmi_works  = true;
static uint32_t faultmask  = 0U;

/* What the tests make go wrong. */
static int     cut_at             = 0;
static int     fail_program_at    = 0;
static int     corrupt_program_at = 0;
static int     fail_erase_at      = 0;
static int     break_program_at   = 0;
static int     break_erase_at     = 0;
static bool    fail_slots         = false;
static jmp_buf power_lost;

/* The two pages the test expects ee to use. */
static uint32_t pages_at   = 0U;
static uint32_t pages_size = 0U;

/* assert_param, as CubeMX builds it with Enable Full Assert. */
static jmp_buf assert_return;
static bool    assert_expected = false;
static int     asserts         = 0;

/* The fake osal. ee makes its mutex once in a run and keeps it, so where it
   was made is kept from one test to the next. */
static osal_err_t          lock_result        = OSAL_ERR_NONE;
static bool                mutex_create_fails = false;
static const osal_mutex_t *mutex_created_at   = NULL;
static int                 mutex_creates      = 0;
static int                 mutex_takes        = 0;
static int                 mutex_gives        = 0;
static int                 mutex_held         = 0;
static uint32_t            mutex_last_wait    = 0U;

/* The user's data, and what it should hold. */
static uint8_t data[DATA_MAX];
static uint8_t expect[DATA_MAX];

/*
 * ****************************************************************************************************
 * Private function prototypes
 * ****************************************************************************************************
*/

static void              flash_fault(const char *what);
static void              ecc_check(uint32_t address, uint32_t size);
static void              ecc_raise(uint32_t address);
#if defined(ECC_NMI) || defined(ECC_FAULT)
static void              break_step(uint32_t address);
#endif
static bool              ecc_family(void);
static uint32_t          flash_bytes(void);
static void              flash_touch(uint32_t address, uint32_t size);
static void              flash_fresh(void);
static void              counts_clear(void);
static uint32_t          rng(void);
static bool              erase_area(const FLASH_EraseInitTypeDef *erase, uint32_t *start, uint32_t *size);
static uint32_t          erase_bank(uint32_t address);
static HAL_StatusTypeDef program(uint32_t type, uint32_t address, const uint8_t *bytes);
static bool              stale_errors(uint32_t address);
static bool              assert_stops(int which);
static uint32_t          page_default(void);
static void              pages_expect(uint32_t first, uint32_t size);
static uint32_t          bank2_start(void);
static bool              in_gap(uint32_t offset, uint32_t size);
static void              pages_default(void);
static uint32_t          slot_of(uint32_t size);
static uint32_t          slots_per_page(uint32_t size);
static uint32_t          capacity_of(uint32_t page);
static void              fill(uint8_t *buffer, uint32_t size, uint32_t version);
static ee_err_t          reboot(uint32_t size);
static uint32_t          word_at(uint32_t address);
static uint32_t          crc32_ref(const uint8_t *bytes, uint32_t size);
static int               erases_of(uint32_t address);
static void              write_versions(uint32_t size, uint32_t first, uint32_t last);
static void              read_expect(uint32_t size, uint32_t version);
static void              power_cut_once(uint32_t size, uint32_t versions, int cut);
static void              power_cut_all(uint32_t size);

/*
 * ****************************************************************************************************
 * Public function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Where assert_param lands with USE_FULL_ASSERT, as the user's main.c defines it.
 *
 * A test that expects it jumps back to assert_stops(). Anywhere else a valid
 * call tripped an assert, which fails the test.
 *
 * @param[in] file  Source file of the assert.
 * @param[in] line  Its line.
 */
void assert_failed(uint8_t *file, uint32_t line)
{
    (void)file;
    (void)line;

    asserts++;

    if (!assert_expected)
    {
        TEST_FAIL_MESSAGE("assert_param stopped a valid call");
    }

    longjmp(assert_return, 1);
}

/*****************************************************************************************************/
/**
 * @brief Where ee reads the flash at an STM32 address: the same byte of the model.
 *
 * A read that takes in a step with a broken ECC raises the error the real
 * flash would, as it is made.
 *
 * @param[in] address  An address inside the flash.
 * @param[in] size     Bytes ee is about to read from there.
 * @return The byte in the model.
 */
const uint8_t *test_flash_at(uint32_t address, uint32_t size)
{
    static const uint8_t outside[UNIT] = { 0U };
    const uint8_t       *at            = outside;

    if ((address < FLASH_BASE) || (size > flash_bytes()) ||
        ((address - FLASH_BASE) > (flash_bytes() - size)) || in_gap(address - FLASH_BASE, size))
    {
        flash_fault("read outside the flash");
    }
    else
    {
        at = &flash[address - FLASH_BASE];
        ecc_check(address, size);
    }

    return at;
}

/*****************************************************************************************************/
/**
 * @brief What ee hands the HAL as the address of its data, on a family that reads it by address.
 *
 * A pointer on a PC does not fit the HAL's uint32_t, so the model keeps the
 * pointer and gives a token in its place.
 *
 * @param[in] data  The data.
 * @return The token.
 */
uint32_t test_data_address(const void *data)
{
    data_given = (const uint8_t *)data;

    return RAM_TOKEN;
}

/*****************************************************************************************************/
/**
 * @brief SET_BIT() on a register of the model: on the ECC flags, a 1 clears the flag, as on the chip.
 *
 * @param[in,out] reg   The register.
 * @param[in]     bits  The bits written as 1.
 */
void test_set_bit(__IO uint32_t *reg, uint32_t bits)
{
    if ((reg == &test_flash_regs.ECCR) || (reg == &test_flash_regs.ECCDETR))
    {
        *reg &= ~bits;
    }
    else
    {
        *reg |= bits;
    }
}

/*****************************************************************************************************/
/**
 * @brief The core's FAULTMASK, as the model keeps it.
 *
 * @return 1 while every interrupt and fault is held off.
 */
uint32_t __get_FAULTMASK(void)
{
    return faultmask;
}

/*****************************************************************************************************/
/**
 * @brief Set the core's FAULTMASK in the model.
 *
 * @param[in] value  1 to hold off every interrupt and fault, 0 to let them through.
 */
void __set_FAULTMASK(uint32_t value)
{
    faultmask = value & 1U;
}

/*****************************************************************************************************/
/**
 * @brief Unlock the model, as HAL_FLASH_Unlock() unlocks the flash.
 *
 * @return HAL_OK.
 */
HAL_StatusTypeDef HAL_FLASH_Unlock(void)
{
    unlocked = true;

    return HAL_OK;
}

/*****************************************************************************************************/
/**
 * @brief Lock the model again.
 *
 * @return HAL_OK.
 */
HAL_StatusTypeDef HAL_FLASH_Lock(void)
{
    unlocked = false;

    return HAL_OK;
}

#if defined(TEST_FAMILY_H5) || defined(TEST_FAMILY_H7)
/*****************************************************************************************************/
/**
 * @brief Write one step, read from the address of the data, as the H5 and H7 HAL do.
 *
 * @param[in] TypeProgram   What to write.
 * @param[in] FlashAddress  Where.
 * @param[in] DataAddress   The address of the data.
 * @return HAL_OK, or HAL_ERROR as the flash would answer.
 */
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t TypeProgram, uint32_t FlashAddress, uint32_t DataAddress)
{
    HAL_StatusTypeDef status = HAL_ERROR;

    /* The HAL reads the data a word at a time. */
    if ((DataAddress != RAM_TOKEN) || (data_given == NULL) || (((uintptr_t)data_given % 4U) != 0U))
    {
        flash_fault("data given by an address the HAL cannot read");
    }
    else
    {
        status = program(TypeProgram, FlashAddress, data_given);
    }

    return status;
}
#elif defined(TEST_FAMILY_L0)
/*****************************************************************************************************/
/**
 * @brief Write one word, given as a uint32_t, as the L0 HAL takes it.
 *
 * @param[in] TypeProgram  What to write.
 * @param[in] Address      Where.
 * @param[in] Data         The word.
 * @return HAL_OK, or HAL_ERROR as the flash would answer.
 */
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t TypeProgram, uint32_t Address, uint32_t Data)
{
    uint8_t bytes[STEP];

    memcpy(bytes, &Data, sizeof(bytes));

    return program(TypeProgram, Address, bytes);
}
#else
/*****************************************************************************************************/
/**
 * @brief Write one step, given as a uint64_t, as the G4 and F4 HAL take it.
 *
 * @param[in] TypeProgram  What to write.
 * @param[in] Address      Where.
 * @param[in] Data         The value. An F4 writing a word takes its low half.
 * @return HAL_OK, or HAL_ERROR as the flash would answer.
 */
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t TypeProgram, uint32_t Address, uint64_t Data)
{
    uint8_t bytes[STEP];

#if defined(TEST_FAMILY_F4)
    /* The HAL casts it to a word and drops the rest. Anything there means the
       caller read past its data to fill it. */
    if ((Data >> 32U) != 0U)
    {
        flash_fault("a word written with more than a word of data");
    }
#endif

    memcpy(bytes, &Data, sizeof(bytes));

    return program(TypeProgram, Address, bytes);
}
#endif

/*****************************************************************************************************/
/**
 * @brief Erase the page or sector the HAL is asked for, if this family's HAL would find it.
 *
 * @param[in]  pEraseInit  What to erase.
 * @param[out] PageError   0xFFFFFFFF when it was erased, as the HAL reports it.
 * @return HAL_OK, or HAL_ERROR as the flash would answer.
 */
HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef *pEraseInit, uint32_t *PageError)
{
    HAL_StatusTypeDef status = HAL_ERROR;
    uint32_t          start  = 0U;
    uint32_t          size   = 0U;
    uint32_t          i      = 0U;

    *PageError = 0U;

    if (!unlocked)
    {
        flash_fault("erased while locked");
    }
    else if (!erase_area(pEraseInit, &start, &size))
    {
        flash_fault("erase of no page this family has");
    }
    else if (stale_errors(start))
    {
        /* Refused, the flags cleared, as the HAL does. */
    }
    else
    {
        if (erases < (int)LOG_MAX)
        {
            erase_log[erases]    = *pEraseInit;
            erase_log_at[erases] = start;
            erase_ops[erases]    = ops + 1;
        }

        erases++;
        ops++;
        flash_touch(start, size);

        if (ops == cut_at)
        {
            /* Half erased: each bit is either erased or as it was, and on a
               family with ECC any step may be left with a broken one. */
            for (i = 0U; i < size; i++)
            {
                uint8_t old = flash[start - FLASH_BASE + i];

                flash[start - FLASH_BASE + i] = (uint8_t)(ERASED ^ ((uint8_t)rng() & (old ^ ERASED)));

                if ((i % STEP) == 0U)
                {
                    broken[(start - FLASH_BASE + i) / STEP] = (uint8_t)(ecc_family() && ((rng() & 1U) != 0U));
                }
            }

            longjmp(power_lost, 1);
        }

        if (erases != fail_erase_at)
        {
            memset(&flash[start - FLASH_BASE], ERASED, size);
            memset(&broken[(start - FLASH_BASE) / STEP], 0, size / STEP);

            for (i = 0U; i < size; i += ERASE_GRAIN)
            {
                erase_counts[(start - FLASH_BASE + i) / ERASE_GRAIN]++;
            }

            /* An erase that reported success but left a step with a broken
               ECC, as a worn page might. */
            if (erases == break_erase_at)
            {
                broken[(start - FLASH_BASE) / STEP] = 1U;
            }

            *PageError = 0xFFFFFFFFU;
            status     = HAL_OK;
        }
    }

    return status;
}

/*****************************************************************************************************/
/**
 * @brief Create the fake mutex, unless the test says it cannot be made.
 *
 * @param[out] mutex  Mutex to create.
 * @return OSAL_ERR_NONE, or OSAL_ERR_MUTEX when the test says the heap is full.
 */
osal_err_t osal_mutex_create(osal_mutex_t *mutex)
{
    osal_err_t err = OSAL_ERR_MUTEX;

    mutex_creates++;

    if (!mutex_create_fails)
    {
        mutex_created_at = mutex;
        err              = OSAL_ERR_NONE;
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Take the fake mutex, keeping count, and give the answer the test chose.
 *
 * @param[in,out] mutex       Mutex to take.
 * @param[in]     timeout_ms  The wait it was given.
 * @return The answer the test chose.
 */
osal_err_t osal_mutex_lock(osal_mutex_t *mutex, uint32_t timeout_ms)
{
    if ((mutex == NULL) || (mutex != mutex_created_at))
    {
        flash_fault("asked for a mutex ee_init() never made");
    }

    mutex_takes++;
    mutex_last_wait = timeout_ms;

    if (lock_result == OSAL_ERR_NONE)
    {
        mutex_held++;
    }

    return lock_result;
}

/*****************************************************************************************************/
/**
 * @brief Give the fake mutex back, keeping count.
 *
 * @param[in,out] mutex  Mutex to give back.
 */
void osal_mutex_unlock(osal_mutex_t *mutex)
{
    if ((mutex == NULL) || (mutex != mutex_created_at))
    {
        flash_fault("gave back a mutex ee_init() never made");
    }

    if (mutex_held == 0)
    {
        flash_fault("gave back a mutex it did not hold");
    }
    else
    {
        mutex_held--;
    }

    mutex_gives++;
}

/*****************************************************************************************************/
/**
 * @brief Start every test from an erased flash, unlocked mutex and the factory settings.
 */
void setUp(void)
{
    memset(&test_flash_regs, 0, sizeof(test_flash_regs));
#if defined(TEST_FAMILY_G4)
    /* Two banks, as a G474 leaves the factory. */
    test_flash_regs.OPTR = FLASH_OPTR_DBANK;
#endif
    test_flash_size    = FLASH_MAX;
    test_flash_size_kb = (uint16_t)(FLASH_MAX / 1024U);
#if defined(TEST_ADDRESS)
    test_ee_address    = 0U;
#endif

    memset(flash, ERASED, sizeof(flash));
    memset(broken, 0, sizeof(broken));
    memset(&test_scb, 0, sizeof(test_scb));
    memset(&test_syscfg, 0, sizeof(test_syscfg));
    faultmask    = 0U;
    nmi_works    = true;
    touched_low  = 0xFFFFFFFFU;
    touched_high = 0U;
    unlocked     = false;
    data_given   = NULL;
    rng_state    = 1U;

    cut_at             = 0;
    fail_program_at    = 0;
    corrupt_program_at = 0;
    fail_erase_at      = 0;
    break_program_at   = 0;
    break_erase_at     = 0;
    fail_slots         = false;

    lock_result        = OSAL_ERR_NONE;
    mutex_create_fails = false;
    mutex_held         = 0;

    assert_expected = false;
    asserts         = 0;

    memset(data, 0, sizeof(data));
    pages_default();

    /* ee as at power up, not yet set up: a refused ee_init() leaves it so. */
    (void)ee_init(data, 0U);
    counts_clear();
}

/*****************************************************************************************************/
/**
 * @brief Required by Unity. Nothing to undo after a test.
 */
void tearDown(void)
{
}

/*****************************************************************************************************/
/**
 * @brief An RTOS that cannot make the mutex is reported, and ee stays refused.
 *
 * First of all the tests: ee makes its mutex once in a run and keeps it, so
 * only the first ee_init() of the run asks for one.
 */
void test_a_mutex_that_cannot_be_made_is_reported(void)
{
    mutex_create_fails = true;

    TEST_ASSERT_EQUAL_INT(EE_ERR_MUTEX, ee_init(data, SMALL));
    TEST_ASSERT_EQUAL_INT(1, mutex_creates);
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_write());
    TEST_ASSERT_EQUAL_INT(0, mutex_takes);

    mutex_create_fails = false;

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, mutex_creates, "the next ee_init() did not try again");
}

/*****************************************************************************************************/
/**
 * @brief A second ee_init() keeps the mutex it has, rather than leaving it behind in the RTOS.
 */
void test_init_makes_one_mutex(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    counts_clear();

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL + 4U));
    TEST_ASSERT_EQUAL_INT(0, mutex_creates);
}

/*****************************************************************************************************/
/**
 * @brief After an ee_init() that failed, every call is refused without touching the mutex or flash.
 */
void test_calls_after_a_failed_init_are_refused(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, 0U));
    counts_clear();

    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_read());
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_write());
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_format());
    TEST_ASSERT_EQUAL_INT(0, mutex_takes);
    TEST_ASSERT_EQUAL_INT(0, ops);
}

/*****************************************************************************************************/
/**
 * @brief A mutex another thread keeps is reported as a timeout, and the flash is left alone.
 */
void test_a_mutex_held_elsewhere_times_out(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    lock_result = OSAL_ERR_TIMEOUT;
    counts_clear();

    TEST_ASSERT_EQUAL_INT(EE_ERR_TIMEOUT, ee_write());
    TEST_ASSERT_EQUAL_INT(EE_ERR_TIMEOUT, ee_read());
    TEST_ASSERT_EQUAL_INT(EE_ERR_TIMEOUT, ee_format());
    TEST_ASSERT_EQUAL_INT(0, ops);
    TEST_ASSERT_EQUAL_INT(0, mutex_gives);
}

/*****************************************************************************************************/
/**
 * @brief A mutex the RTOS refuses, as from an interrupt, is reported, and the flash is left alone.
 */
void test_a_refused_mutex_is_reported(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    lock_result = OSAL_ERR_MUTEX;
    counts_clear();

    TEST_ASSERT_EQUAL_INT(EE_ERR_MUTEX, ee_write());
    TEST_ASSERT_EQUAL_INT(EE_ERR_MUTEX, ee_read());
    TEST_ASSERT_EQUAL_INT(EE_ERR_MUTEX, ee_format());
    TEST_ASSERT_EQUAL_INT(0, ops);

    lock_result = OSAL_ERR_INVALID;

    TEST_ASSERT_EQUAL_INT(EE_ERR_MUTEX, ee_write());
}

/*****************************************************************************************************/
/**
 * @brief Every call that took the mutex gives it back, whatever the flash answered.
 */
void test_every_call_gives_the_mutex_back(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    counts_clear();

    TEST_ASSERT_EQUAL_INT(EE_ERR_EMPTY, ee_read());
    fill(data, SMALL, 1U);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_write());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_write());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_read());

    fill(data, SMALL, 2U);
    fail_program_at = programs + 1;
    TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_write());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_format());

    TEST_ASSERT_EQUAL_INT(6, mutex_takes);
    TEST_ASSERT_EQUAL_INT(6, mutex_gives);
    TEST_ASSERT_EQUAL_INT(0, mutex_held);
}

/*****************************************************************************************************/
/**
 * @brief The mutex is waited for as long as EE_TIMEOUT_MUTEX_MS says.
 */
void test_the_mutex_wait_is_the_configured_one(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));

    (void)ee_write();
    TEST_ASSERT_EQUAL_UINT32(EE_TIMEOUT_MUTEX_MS, mutex_last_wait);

    mutex_last_wait = 0U;
    (void)ee_read();
    TEST_ASSERT_EQUAL_UINT32(EE_TIMEOUT_MUTEX_MS, mutex_last_wait);
}

/*****************************************************************************************************/
/**
 * @brief A NULL data pointer is stopped by assert_param.
 */
void test_null_data_is_caught_by_assert(void)
{
    if (!assert_stops(0))
    {
        (void)ee_init(NULL, SMALL);
    }

    TEST_ASSERT_EQUAL_INT(1, asserts);
}

/*****************************************************************************************************/
/**
 * @brief The capacity is one page less the page header and the head of one copy.
 */
void test_capacity_is_a_page_less_its_headers(void)
{
    TEST_ASSERT_EQUAL_UINT32(capacity_of(page_default()), (uint32_t)ee_capacity());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    TEST_ASSERT_EQUAL_UINT32(capacity_of(page_default()), (uint32_t)ee_capacity());
}

/*****************************************************************************************************/
/**
 * @brief Data of exactly the capacity is taken, and one byte more is refused.
 */
void test_the_capacity_fits_and_one_more_does_not(void)
{
    uint32_t capacity = (uint32_t)ee_capacity();

    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, capacity + 1U));
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, 0U));
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, capacity));

    fill(data, capacity, 7U);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_write());
    fill(data, capacity, 8U);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_write());
    read_expect(capacity, 8U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A flash with room for only one page is refused, and its capacity is 0.
 */
void test_a_flash_of_one_page_is_refused(void)
{
#if defined(TEST_FAMILY_F4)
    test_flash_size_kb = 16U;
#elif defined(TEST_FAMILY_G4)
    test_flash_regs.OPTR = 0U;
    test_flash_size      = page_default();
#else
    test_flash_size = page_default();
#endif

    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)ee_capacity());
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, SMALL));
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A flash of only two pages is refused: the first holds the program's vector table.
 */
void test_the_first_page_is_never_taken(void)
{
#if defined(TEST_FAMILY_F4)
    /* 16 KB each. */
    test_flash_size_kb = 32U;
#elif defined(TEST_FAMILY_G4)
    test_flash_regs.OPTR = 0U;
    test_flash_size      = 2U * page_default();
#elif defined(TEST_FAMILY_L0)
    test_flash_size = 2U * page_default();
#else
    /* Two banks, with one page of them asked for by its address. */
    test_ee_address = FLASH_BASE;
#endif

    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)ee_capacity());
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, SMALL));
    TEST_ASSERT_EQUAL_INT(0, erases);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Before anything is written, a read says so and leaves the data as it was.
 */
void test_nothing_written_reads_empty_and_leaves_the_data(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    fill(data, SMALL, 3U);
    fill(expect, SMALL, 3U);

    TEST_ASSERT_EQUAL_INT(EE_ERR_EMPTY, ee_read());
    TEST_ASSERT_EQUAL_MEMORY(expect, data, SMALL);
    TEST_ASSERT_EQUAL_INT(0, ops);
}

/*****************************************************************************************************/
/**
 * @brief What was written is read back after a reset.
 */
void test_a_write_survives_a_reset(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 3U);

    read_expect(SMALL, 3U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Writing what the newest copy already holds costs the flash nothing, before a reset or after.
 */
void test_unchanged_data_writes_nothing(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 1U);
    counts_clear();

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_write());
    TEST_ASSERT_EQUAL_INT(0, ops);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(SMALL));
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_read());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_write());
    TEST_ASSERT_EQUAL_INT(0, ops);
}

/*****************************************************************************************************/
/**
 * @brief Copies go one after another into the page, with one erase to start it and none after.
 */
void test_writes_append_without_an_erase(void)
{
    uint32_t slots = slots_per_page(SMALL);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots);

    TEST_ASSERT_EQUAL_INT(1, erases);
    TEST_ASSERT_EQUAL_INT((int)(((slot_of(SMALL) / STEP) * slots) + (UNIT / STEP)), programs);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Copies that fill a page to its last byte all go in it, and the next starts the other page.
 */
void test_copies_fill_a_page_to_its_last_byte(void)
{
    uint32_t units  = (pages_size / UNIT) - 1U;
    uint32_t copies = 3U;
    uint32_t size   = 0U;

    /* The fewest copies that share the page after its header exactly. */
    while ((units % copies) != 0U)
    {
        copies++;
    }

    size = ((units / copies) * UNIT) - HEAD;
    TEST_ASSERT_TRUE(size <= (uint32_t)ee_capacity());

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, size));
    write_versions(size, 1U, copies);
    TEST_ASSERT_EQUAL_INT(1, erases);

    write_versions(size, copies + 1U, copies + 1U);
    TEST_ASSERT_EQUAL_INT(2, erases);
    read_expect(size, copies + 1U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief The copy after a full page starts the other one, and both pages take turns.
 */
void test_a_full_page_moves_to_the_other(void)
{
    uint32_t slots = slots_per_page(SMALL);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots);
    TEST_ASSERT_EQUAL_INT(1, erases_of(pages_at));
    TEST_ASSERT_EQUAL_INT(0, erases_of(pages_at + pages_size));

    write_versions(SMALL, slots + 1U, slots + 1U);
    TEST_ASSERT_EQUAL_INT(1, erases_of(pages_at + pages_size));

    write_versions(SMALL, slots + 2U, (2U * slots) + 1U);
    TEST_ASSERT_EQUAL_INT(2, erases_of(pages_at));

    read_expect(SMALL, (2U * slots) + 1U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Many writes wear both pages evenly, one erase per page of copies.
 */
void test_the_pages_wear_evenly(void)
{
    uint32_t slots  = slots_per_page(SMALL);
    uint32_t writes = (slots * 10U) + 1U;

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, writes);

    TEST_ASSERT_EQUAL_INT(6, erases_of(pages_at));
    TEST_ASSERT_EQUAL_INT(5, erases_of(pages_at + pages_size));
    read_expect(SMALL, writes);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Without EE_ADDRESS, ee keeps to the last two pages of the flash and touches nothing else.
 */
void test_only_the_last_two_pages_are_touched(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, (2U * slots_per_page(SMALL)) + 3U);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_format());

    TEST_ASSERT_EQUAL_HEX32(FLASH_BASE + flash_bytes() - (2U * page_default()), touched_low);
    TEST_ASSERT_EQUAL_HEX32(FLASH_BASE + flash_bytes() - 1U, touched_high);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief The flash is unlocked only inside a call, and locked again whatever happened.
 */
void test_the_flash_is_locked_after_every_call(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    TEST_ASSERT_FALSE(unlocked);

    write_versions(SMALL, 1U, 1U);
    TEST_ASSERT_FALSE(unlocked);

    fill(data, SMALL, 2U);
    fail_program_at = programs + 1;
    TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_write());
    TEST_ASSERT_FALSE(unlocked);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_read());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_format());
    TEST_ASSERT_FALSE(unlocked);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief The flash holds what the README says: a page header, then copies of sequence, CRC and data.
 */
void test_the_layout_on_flash_is_as_documented(void)
{
    uint8_t  head[4U + SMALL];
    uint32_t slot   = 0U;
    uint32_t seq    = 0U;
    uint32_t i      = 0U;

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 2U);

    /* The page: its magic, then the size and its complement. */
    TEST_ASSERT_EQUAL_HEX32(MAGIC, word_at(pages_at));
    TEST_ASSERT_EQUAL_HEX32(SMALL | ((SMALL ^ 0xFFFFU) << 16U), word_at(pages_at + 4U));

    for (i = 8U; i < UNIT; i++)
    {
        TEST_ASSERT_EQUAL_HEX8(ERASED, flash[pages_at - FLASH_BASE + i]);
    }

    /* Each copy: its sequence number, the CRC-32 of that and the data, the
       data, then erased bytes to the end of its last unit. */
    for (seq = 1U; seq <= 2U; seq++)
    {
        slot = pages_at + UNIT + ((seq - 1U) * slot_of(SMALL));
        fill(expect, SMALL, seq);
        memcpy(head, &seq, 4U);
        memcpy(&head[4], expect, SMALL);

        TEST_ASSERT_EQUAL_HEX32(seq, word_at(slot));
        TEST_ASSERT_EQUAL_HEX32(crc32_ref(head, sizeof(head)), word_at(slot + 4U));
        TEST_ASSERT_EQUAL_MEMORY(expect, &flash[slot - FLASH_BASE + HEAD], SMALL);

        for (i = HEAD + SMALL; i < slot_of(SMALL); i++)
        {
            TEST_ASSERT_EQUAL_HEX8(ERASED, flash[slot - FLASH_BASE + i]);
        }
    }
}

/*****************************************************************************************************/
/**
 * @brief Data that grew reads the old copy into its front and leaves the rest as it was.
 */
void test_a_grown_size_reads_the_old_front(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 5U, 5U);

    memset(data, 0x5A, sizeof(data));
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(SMALL + 12U));
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_read());

    fill(expect, SMALL, 5U);
    memset(&expect[SMALL], 0x5A, 12U);
    TEST_ASSERT_EQUAL_MEMORY(expect, data, SMALL + 12U);
}

/*****************************************************************************************************/
/**
 * @brief Data that shrank reads what still fits of the old copy.
 */
void test_a_shrunk_size_reads_what_fits(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 6U, 6U);

    memset(data, 0x5A, sizeof(data));
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(SMALL - 8U));
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_read());

    fill(expect, SMALL, 6U);
    TEST_ASSERT_EQUAL_MEMORY(expect, data, SMALL - 8U);
    TEST_ASSERT_EQUAL_HEX8(0x5A, data[SMALL - 8U]);
}

/*****************************************************************************************************/
/**
 * @brief A new size starts the other page at once, and is what a reset finds.
 */
void test_a_new_size_starts_a_page_and_survives_a_reset(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 2U);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(SMALL + 12U));
    counts_clear();
    write_versions(SMALL + 12U, 3U, 3U);
    TEST_ASSERT_EQUAL_INT(1, erases);
    TEST_ASSERT_EQUAL_HEX32(pages_at + pages_size, erase_log_at[0]);

    read_expect(SMALL + 12U, 3U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief ee_format() erases both pages, and the next write starts over.
 */
void test_format_forgets_everything(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 2U);
    counts_clear();

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_format());
    TEST_ASSERT_EQUAL_INT(2, erases);
    TEST_ASSERT_EQUAL_INT(EE_ERR_EMPTY, ee_read());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(SMALL));
    TEST_ASSERT_EQUAL_INT(EE_ERR_EMPTY, ee_read());

    write_versions(SMALL, 50U, 50U);
    TEST_ASSERT_EQUAL_HEX32(1U, word_at(pages_at + UNIT));
    read_expect(SMALL, 50U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A write the flash refuses is reported, its slot is not used again, and the next write works.
 */
void test_a_refused_write_is_reported_and_the_next_works(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 2U);

    fill(data, SMALL, 3U);
    fail_program_at = programs + 1;
    TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_write());
    read_expect(SMALL, 2U);

    write_versions(SMALL, 4U, 4U);
    read_expect(SMALL, 4U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A write that reads back wrong is reported, and a reset finds the copy before it.
 */
void test_a_wrong_read_back_is_reported(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 2U);

    fill(data, SMALL, 3U);
    corrupt_program_at = programs + 1 + (int)(HEAD / STEP);
    TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_write());

    read_expect(SMALL, 2U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief An erase the flash refuses is reported, and the copies already there stay readable.
 */
void test_a_refused_erase_is_reported_and_the_old_copy_stays(void)
{
    uint32_t slots = slots_per_page(SMALL);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots);

    fill(data, SMALL, slots + 1U);
    fail_erase_at = erases + 1;
    TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_write());
    read_expect(SMALL, slots);

    write_versions(SMALL, slots + 2U, slots + 2U);
    read_expect(SMALL, slots + 2U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief The page with the newest copy is never erased, even when every copy after it fails.
 *
 * The page in use is full, the other is started, and then the flash refuses
 * every copy. Once the new page has filled with refused copies, the next one
 * has to start it again rather than erase the page with the last good copy.
 */
void test_the_page_with_the_newest_copy_is_never_erased(void)
{
    uint32_t slots = slots_per_page(SMALL);
    uint32_t i     = 0U;

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots);

    fail_slots = true;

    for (i = 0U; i < ((3U * slots) + 2U); i++)
    {
        /* Versions none of the good copies hold, or ee rightly writes nothing. */
        fill(data, SMALL, 0x10000U + i);
        TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_write());
    }

    TEST_ASSERT_EQUAL_INT(1, erases_of(pages_at));
    TEST_ASSERT_TRUE(erases_of(pages_at + pages_size) >= 3);

    fail_slots = false;
    read_expect(SMALL, slots);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

#if defined(STALE_ERRORS)
/*****************************************************************************************************/
/**
 * @brief Error flags left from before, as OPTVERR after power up, do not fail the first write.
 */
void test_stale_error_flags_do_not_fail_the_first_write(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));

    test_flash_regs.SR  = STALE_ERRORS;
    test_flash_regs.SR2 = STALE_ERRORS & 0x7FFFFFFFU;
    write_versions(SMALL, 1U, 1U);

    test_flash_regs.SR  = STALE_ERRORS;
    test_flash_regs.SR2 = STALE_ERRORS & 0x7FFFFFFFU;
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_format());
    TEST_ASSERT_EQUAL_INT(0, faults);
}
#endif

/*****************************************************************************************************/
/**
 * @brief A newest copy that no longer matches its CRC is passed over for the one before it.
 */
void test_a_damaged_newest_copy_gives_the_one_before(void)
{
    uint32_t newest = pages_at + UNIT + (2U * slot_of(SMALL));

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 3U);

    flash[newest - FLASH_BASE + HEAD + 3U] ^= 0x10U;

    read_expect(SMALL, 2U);

    /* The damaged slot is passed over, never written again. */
    write_versions(SMALL, 4U, 4U);
    read_expect(SMALL, 4U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A page whose header was cut short is not believed, and a write starts it again.
 */
void test_a_page_header_cut_short_is_ignored(void)
{
    uint32_t head = SMALL | ((SMALL ^ 0xFFFFU) << 16U);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 1U);

    /* The size half written: its complement does not match. */
    head ^= 0x00010000U;
    memcpy(&flash[pages_at - FLASH_BASE + 4U], &head, 4U);

    memset(data, 0x5A, SMALL);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(SMALL));
    TEST_ASSERT_EQUAL_INT(EE_ERR_EMPTY, ee_read());

    write_versions(SMALL, 2U, 2U);
    read_expect(SMALL, 2U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief After a reset, the next copy goes right after the newest, in the page it is in, with no erase.
 */
void test_a_reset_carries_on_where_it_left_off(void)
{
    uint32_t slots = slots_per_page(SMALL);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots + 2U);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(SMALL));
    counts_clear();
    write_versions(SMALL, slots + 3U, slots + 3U);

    TEST_ASSERT_EQUAL_INT(0, erases);
    TEST_ASSERT_EQUAL_HEX32(slots + 3U, word_at(pages_at + pages_size + UNIT + (2U * slot_of(SMALL))));
    read_expect(SMALL, slots + 3U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A page whose magic is wrong is not believed, even with its size and complement right.
 */
void test_a_page_without_the_magic_is_ignored(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 1U);

    flash[pages_at - FLASH_BASE + 2U] ^= 0x01U;

    memset(data, 0x5A, SMALL);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(SMALL));
    TEST_ASSERT_EQUAL_INT(EE_ERR_EMPTY, ee_read());
}

#if defined(ECC_NMI) || defined(ECC_FAULT)
/*****************************************************************************************************/
/**
 * @brief A newest copy with an ECC error is passed over for the one before, though its bytes look right.
 */
void test_an_ecc_error_in_the_newest_copy_gives_the_one_before(void)
{
    uint32_t newest = pages_at + UNIT + (2U * slot_of(SMALL));

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 3U);

    break_step(newest + HEAD);
    read_expect(SMALL, 2U);
    TEST_ASSERT_TRUE(ecc_errors > 0);

    /* Its slot is never written again. */
    write_versions(SMALL, 4U, 4U);
    read_expect(SMALL, 4U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A page header with an ECC error is not believed, and a write starts the page again.
 */
void test_an_ecc_error_in_a_page_header_ignores_the_page(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 1U);

    break_step(pages_at);
    memset(data, 0x5A, SMALL);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(SMALL));
    TEST_ASSERT_EQUAL_INT(EE_ERR_EMPTY, ee_read());

    write_versions(SMALL, 2U, 2U);
    read_expect(SMALL, 2U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief An ECC error that turns up in the newest copy after ee_init() is reported by ee_read().
 */
void test_an_ecc_error_found_by_a_read_is_reported(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 2U);

    break_step(pages_at + UNIT + slot_of(SMALL) + HEAD);
    TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_read());
    TEST_ASSERT_EQUAL_INT(0, faults);

    /* No flag is left behind for the rest of the program to find. */
#if defined(ECC_FAULT)
    TEST_ASSERT_EQUAL_HEX32(0U, test_flash_regs.SR & FLASH_FLAG_DBECCERR_BANK1);
    TEST_ASSERT_EQUAL_HEX32(0U, test_flash_regs.SR2 & (FLASH_FLAG_DBECCERR_BANK2 & 0x7FFFFFFFU));
#else
    TEST_ASSERT_EQUAL_HEX32(0U, ECC_FLAGS);
#endif
}

/*****************************************************************************************************/
/**
 * @brief A newest copy with an ECC error is not taken as holding the data: a write makes a new one.
 */
void test_an_ecc_error_makes_unchanged_data_written_again(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 1U);

    break_step(pages_at + UNIT + HEAD);
    counts_clear();
    write_versions(SMALL, 1U, 1U);

    TEST_ASSERT_TRUE(programs > 0);
    read_expect(SMALL, 1U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A slot that reads as erased but has an ECC error, a write the power cut at its start, is never written.
 */
void test_an_erased_looking_slot_with_an_ecc_error_is_passed_over(void)
{
    uint32_t third = pages_at + UNIT + (2U * slot_of(SMALL));

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 2U);

    break_step(third);
    read_expect(SMALL, 2U);

    /* The model fails the test if anything is written over the broken step. */
    write_versions(SMALL, 3U, 3U);
    TEST_ASSERT_EQUAL_HEX32(3U, word_at(third + slot_of(SMALL)));
    read_expect(SMALL, 3U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A copy that reads back with an ECC error is reported, and a reset finds the one before it.
 */
void test_a_write_that_reads_back_with_an_ecc_error_is_reported(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 2U);

    fill(data, SMALL, 3U);
    break_program_at = programs + 1;
    TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_write());

    read_expect(SMALL, 2U);
    write_versions(SMALL, 4U, 4U);
    read_expect(SMALL, 4U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A page header that reads back with an ECC error is reported, and the next write starts it again.
 */
void test_a_page_header_that_reads_back_with_an_ecc_error_is_reported(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));

    fill(data, SMALL, 1U);
    break_program_at = 1;
    TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_write());

    write_versions(SMALL, 2U, 2U);
    read_expect(SMALL, 2U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief An erase that leaves a unit with an ECC error is reported, and the old copies stay.
 */
void test_an_erase_that_leaves_an_ecc_error_is_reported(void)
{
    uint32_t slots = slots_per_page(SMALL);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots);

    fill(data, SMALL, slots + 1U);
    break_erase_at = erases + 1;
    TEST_ASSERT_EQUAL_INT(EE_ERR_FLASH, ee_write());
    read_expect(SMALL, slots);

    write_versions(SMALL, slots + 2U, slots + 2U);
    read_expect(SMALL, slots + 2U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}
#endif

#if defined(ECC_NMI)
/*****************************************************************************************************/
/**
 * @brief An ECC NMI while ee is not reading its pages is left to the rest of NMI_Handler.
 */
void test_an_nmi_while_ee_is_idle_is_not_taken(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 1U);

    ECC_FLAGS = FLASH_ECCR_ECCD;
    TEST_ASSERT_FALSE(ee_nmi());
    TEST_ASSERT_EQUAL_HEX32(FLASH_ECCR_ECCD, ECC_FLAGS);
}

/*****************************************************************************************************/
/**
 * @brief An ECC flag left set from before ee started does not make a good copy look bad.
 */
void test_a_stale_ecc_flag_does_not_hide_a_good_copy(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 2U);

    ECC_FLAGS = FLASH_ECCR_ECCD;
    read_expect(SMALL, 2U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief An ECC flag that raised no NMI still marks the copy as bad, and is cleared.
 */
void test_an_ecc_flag_that_raised_no_nmi_still_counts(void)
{
    uint32_t newest = pages_at + UNIT + (2U * slot_of(SMALL));

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 3U);

    nmi_works = false;
    break_step(newest + HEAD);
    read_expect(SMALL, 2U);
    TEST_ASSERT_EQUAL_INT(0, nmis);
    TEST_ASSERT_EQUAL_HEX32(0U, ECC_FLAGS);
}

#if defined(TEST_FAMILY_G4)
/*****************************************************************************************************/
/**
 * @brief A G4 with one bank flags an error in the upper half of a 128 bit read apart, and ee takes it.
 */
void test_g4_an_ecc_error_in_the_upper_half_is_taken(void)
{
    uint32_t newest = 0U;

    test_flash_regs.OPTR = 0U;
    pages_default();
    newest = pages_at + UNIT + (2U * slot_of(SMALL));

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 3U);

    /* A step of the copy in the upper half of a 16 byte read. */
    if ((newest & 0x8U) == 0U)
    {
        newest += 8U;
    }

    break_step(newest);
    read_expect(SMALL, 2U);
    TEST_ASSERT_TRUE(ecc_errors > 0);
    TEST_ASSERT_EQUAL_INT(0, faults);
}
#endif
#else
/*****************************************************************************************************/
/**
 * @brief Where the flash raises no ECC NMI, ee_nmi() never takes one.
 */
void test_ee_nmi_takes_nothing_here(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 1U);

    TEST_ASSERT_FALSE(ee_nmi());
}
#endif

#if defined(ECC_FAULT)
/*****************************************************************************************************/
/**
 * @brief After reading through an ECC error, FAULTMASK and BFHFNMIGN are back as they were.
 */
void test_h7_fault_masking_is_put_back(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 3U);
    break_step(pages_at + UNIT + (2U * slot_of(SMALL)));

    read_expect(SMALL, 2U);
    TEST_ASSERT_EQUAL_UINT32(0U, faultmask);
    TEST_ASSERT_EQUAL_HEX32(0U, test_scb.CCR & SCB_CCR_BFHFNMIGN_Msk);
    TEST_ASSERT_EQUAL_HEX32(0U, test_flash_regs.SR & FLASH_FLAG_DBECCERR_BANK1);
    TEST_ASSERT_EQUAL_HEX32(0U, test_flash_regs.SR2 & (FLASH_FLAG_DBECCERR_BANK2 & 0x7FFFFFFFU));
}
#endif

/*****************************************************************************************************/
/**
 * @brief A power cut at any erase or write leaves the copy before it or the new one, never neither.
 *
 * Every erase and write of a run that turns both pages over a few times is
 * tried as the moment the power goes, each erase and its neighbours always,
 * the rest evenly spread when there are too many. After each, ee starts again
 * as a reset would, has to find the old data or the new, and has to go on
 * writing from there.
 */
void test_a_power_cut_at_any_point_keeps_the_old_or_the_new(void)
{
#if defined(CUT_ADDRESS)
    test_ee_address = CUT_ADDRESS;
    pages_expect(CUT_ADDRESS, 0x4000U);
#endif

    ecc_total = 0;
    power_cut_all(CUT_SIZE);

    /* Small copies too, unless a page holds thousands of them. */
    if (slots_per_page(SMALL) <= 1024U)
    {
        power_cut_all(SMALL);
    }

    /* On a family with ECC, some cuts left a unit that raised an error. */
    TEST_ASSERT_TRUE((ecc_total > 0) == ecc_family());
}

#if defined(TEST_ADDRESS)
/*****************************************************************************************************/
/**
 * @brief An EE_ADDRESS that is not the start of a page is refused.
 */
void test_an_address_off_a_page_is_refused(void)
{
    test_ee_address = FLASH_BASE + page_default() + UNIT;

    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, SMALL));
    TEST_ASSERT_EQUAL_UINT32(0U, (uint32_t)ee_capacity());
}

/*****************************************************************************************************/
/**
 * @brief An EE_ADDRESS outside the flash, or of the last page alone, is refused.
 */
void test_an_address_outside_the_flash_is_refused(void)
{
    test_ee_address = FLASH_BASE + flash_bytes();
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, SMALL));

    test_ee_address = FLASH_BASE + flash_bytes() - page_default();
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, SMALL));

    test_ee_address = FLASH_BASE - (2U * page_default());
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, SMALL));
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief With EE_ADDRESS, ee keeps to the two pages there and touches nothing else.
 */
void test_the_pages_at_the_address_are_the_ones_used(void)
{
    uint32_t at = FLASH_BASE + (4U * page_default());

#if defined(TEST_FAMILY_F4)
    /* Sectors 5 and 6, of 128 KB. */
    at = 0x08020000U;
#endif
    test_ee_address = at;
    pages_expect(at, page_default());

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, (2U * slots_per_page(SMALL)) + 3U);

    TEST_ASSERT_EQUAL_HEX32(at, touched_low);
    TEST_ASSERT_EQUAL_HEX32(at + (2U * page_default()) - 1U, touched_high);
    read_expect(SMALL, (2U * slots_per_page(SMALL)) + 3U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}
#endif

#if defined(TEST_FAMILY_G4)
/*****************************************************************************************************/
/**
 * @brief A G4 with two banks keeps to the last two pages of bank 2, numbered within it.
 */
void test_g4_the_last_pages_are_in_bank_2(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_INT(2, erases);
    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_2, erase_log[0].Banks);
    TEST_ASSERT_EQUAL_UINT32(126U, erase_log[0].Page);
    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_2, erase_log[1].Banks);
    TEST_ASSERT_EQUAL_UINT32(127U, erase_log[1].Page);
    TEST_ASSERT_EQUAL_UINT32(1U, erase_log[1].NbPages);
}

/*****************************************************************************************************/
/**
 * @brief A G4 with its DBANK option off has one bank of 4 KB pages, numbered through the flash.
 */
void test_g4_one_bank_has_4k_pages(void)
{
    test_flash_regs.OPTR = 0U;
    pages_default();

    TEST_ASSERT_EQUAL_UINT32(capacity_of(0x1000U), (uint32_t)ee_capacity());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(126U, erase_log[0].Page);
    TEST_ASSERT_EQUAL_UINT32(127U, erase_log[1].Page);
    read_expect(SMALL, slots_per_page(SMALL) + 1U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

#if defined(TEST_ADDRESS)
/*****************************************************************************************************/
/**
 * @brief Two pages either side of the banks are each erased in their own bank.
 */
void test_g4_pages_either_side_of_the_banks(void)
{
    test_ee_address = FLASH_BASE + (FLASH_MAX / 2U) - 0x800U;
    pages_expect(test_ee_address, 0x800U);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_1, erase_log[0].Banks);
    TEST_ASSERT_EQUAL_UINT32(127U, erase_log[0].Page);
    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_2, erase_log[1].Banks);
    TEST_ASSERT_EQUAL_UINT32(0U, erase_log[1].Page);
}
#endif

#if defined(TEST_ADDRESS)
/*****************************************************************************************************/
/**
 * @brief An EE_ADDRESS between the banks of a 256 KB G474, or up against them, is refused.
 */
void test_g4_an_address_between_the_banks_is_refused(void)
{
    test_flash_size = 0x40000U;

    /* Nothing there at all, then one page of bank 1 with nothing after it. */
    test_ee_address = 0x08030000U;
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, SMALL));

    test_ee_address = 0x0801F800U;
    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, SMALL));

    /* The last two of bank 1 are fine. */
    test_ee_address = 0x0801F000U;
    pages_expect(test_ee_address, 0x800U);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 2U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}
#endif

/*****************************************************************************************************/
/**
 * @brief A G4 with 128 KB has its banks of 64 KB, the second at 256 KB, and ee its last two pages.
 */
void test_g4_a_smaller_chip(void)
{
    test_flash_size = 0x20000U;
    pages_default();

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_2, erase_log[0].Banks);
    TEST_ASSERT_EQUAL_UINT32(30U, erase_log[0].Page);
    TEST_ASSERT_EQUAL_UINT32(31U, erase_log[1].Page);
    TEST_ASSERT_EQUAL_INT(0, faults);
}
#endif

#if defined(TEST_FAMILY_H5)
/*****************************************************************************************************/
/**
 * @brief With the banks of an H503 changed over, the last sectors in the map are those of bank 1.
 */
void test_h5_swapped_banks_are_erased_by_their_own_name(void)
{
    test_flash_regs.OPTSR_CUR = FLASH_OPTSR_SWAP_BANK;

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_1, erase_log[0].Banks);
    TEST_ASSERT_EQUAL_UINT32(6U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief An H503 keeps to sectors 6 and 7 of bank 2.
 */
void test_h5_the_last_sectors_are_in_bank_2(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(FLASH_TYPEERASE_SECTORS, erase_log[0].TypeErase);
    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_2, erase_log[0].Banks);
    TEST_ASSERT_EQUAL_UINT32(6U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(7U, erase_log[1].Sector);
    TEST_ASSERT_EQUAL_UINT32(1U, erase_log[1].NbSectors);
}

/*****************************************************************************************************/
/**
 * @brief Two sectors either side of the banks are each erased in their own bank.
 */
void test_h5_sectors_either_side_of_the_banks(void)
{
    test_ee_address = FLASH_BASE + 0xE000U;
    pages_expect(test_ee_address, 0x2000U);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_1, erase_log[0].Banks);
    TEST_ASSERT_EQUAL_UINT32(7U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_2, erase_log[1].Banks);
    TEST_ASSERT_EQUAL_UINT32(0U, erase_log[1].Sector);
}
#endif

#if defined(TEST_FAMILY_F4)
/*****************************************************************************************************/
/**
 * @brief A 2 MB F429 keeps to sectors 22 and 23, the last of bank 2, erased as its supply allows.
 */
void test_f4_2mb_uses_sectors_22_and_23(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(FLASH_TYPEERASE_SECTORS, erase_log[0].TypeErase);
    TEST_ASSERT_EQUAL_UINT32(22U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(23U, erase_log[1].Sector);
    TEST_ASSERT_EQUAL_UINT32(VOLTAGE_RANGE, erase_log[1].VoltageRange);
}

/*****************************************************************************************************/
/**
 * @brief A 1 MB F429 split into two banks keeps to the last two of bank 2, 18 and 19.
 */
void test_f4_1mb_in_two_banks_uses_sectors_18_and_19(void)
{
    test_flash_size_kb     = 1024U;
    test_flash_regs.OPTCR = FLASH_OPTCR_DB1M;
    pages_default();

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(18U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(19U, erase_log[1].Sector);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief With the banks of an F429 changed over, the last sectors in the map are those of bank 1.
 */
void test_f4_swapped_banks_use_sectors_10_and_11(void)
{
    test_syscfg.MEMRMP = SYSCFG_MEMRMP_UFB_MODE;

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(10U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(11U, erase_log[1].Sector);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief A 1 MB F4 keeps to sectors 10 and 11.
 */
void test_f4_1mb_uses_sectors_10_and_11(void)
{
    test_flash_size_kb = 1024U;
    pages_default();

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(10U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(11U, erase_log[1].Sector);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Sectors 1 and 2, of 16 KB each, as the README suggests for an F4 to save flash.
 */
void test_f4_small_sectors_at_the_start(void)
{
    test_ee_address = 0x08004000U;
    pages_expect(0x08004000U, 0x4000U);

    TEST_ASSERT_EQUAL_UINT32(capacity_of(0x4000U), (uint32_t)ee_capacity());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(1U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(2U, erase_log[1].Sector);
    read_expect(SMALL, slots_per_page(SMALL) + 1U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Sectors of two sizes, 16 and 64 KB: the capacity is set by the smaller.
 */
void test_f4_sectors_of_two_sizes(void)
{
    test_ee_address = 0x0800C000U;

    TEST_ASSERT_EQUAL_UINT32(capacity_of(0x4000U), (uint32_t)ee_capacity());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(3U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(4U, erase_log[1].Sector);
    read_expect(SMALL, slots_per_page(SMALL) + 1U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Sectors 4 and 5, of 64 and 128 KB: the first fills to its end, and the next copy goes to the second.
 */
void test_f4_sectors_of_64_and_128_kb(void)
{
    uint32_t slots = 0U;

    test_ee_address = 0x08010000U;
    pages_expect(0x08010000U, 0x10000U);
    slots = slots_per_page(SMALL);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots + 1U);

    TEST_ASSERT_EQUAL_UINT32(4U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(5U, erase_log[1].Sector);
    TEST_ASSERT_EQUAL_HEX32(0x0803FFFFU, touched_high);
    TEST_ASSERT_EQUAL_HEX32(MAGIC, word_at(0x08020000U));
    TEST_ASSERT_EQUAL_HEX32(slots + 1U, word_at(0x08020000U + UNIT));
    read_expect(SMALL, slots + 1U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Sectors 11 and 12, either side of the 1 MB mark of a 2 MB F429.
 */
void test_f4_sectors_either_side_of_1mb(void)
{
    test_ee_address = 0x080E0000U;

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(11U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(12U, erase_log[1].Sector);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief An EE_ADDRESS inside a sector rather than at its start is refused.
 */
void test_f4_an_address_inside_a_sector_is_refused(void)
{
    test_ee_address = 0x08004100U;

    TEST_ASSERT_EQUAL_INT(EE_ERR_INVALID, ee_init(data, SMALL));
}
#endif

#if defined(TEST_FAMILY_L0)
/*****************************************************************************************************/
/**
 * @brief An L0 erases its 128 byte pages by address, to 0, and holds 112 bytes.
 */
void test_l0_pages_of_128_bytes_erased_to_0(void)
{
    TEST_ASSERT_EQUAL_UINT32(112U, (uint32_t)ee_capacity());
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_HEX32(FLASH_BASE + FLASH_MAX - 256U, erase_log[0].PageAddress);
    TEST_ASSERT_EQUAL_HEX32(FLASH_BASE + FLASH_MAX - 128U, erase_log[1].PageAddress);
    TEST_ASSERT_EQUAL_HEX8(0x00U, flash[FLASH_MAX - 1U]);
    read_expect(SMALL, slots_per_page(SMALL) + 1U);
}

/*****************************************************************************************************/
/**
 * @brief Data of the whole capacity fits one copy a page, and the two pages take turns.
 */
void test_l0_one_copy_a_page(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, 112U));
    write_versions(112U, 1U, 5U);

    TEST_ASSERT_EQUAL_INT(5, erases);
    read_expect(112U, 5U);
    TEST_ASSERT_EQUAL_INT(0, faults);
}
#endif

#if defined(TEST_FAMILY_H7)
/*****************************************************************************************************/
/**
 * @brief A 1 MB H743 has its bank 2 at 1 MB too, with nothing between the banks.
 */
void test_h7_1mb_has_a_gap_between_the_banks(void)
{
    test_flash_size = 0x100000U;
    pages_expect(0x08140000U, 0x20000U);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_2, erase_log[0].Banks);
    TEST_ASSERT_EQUAL_UINT32(2U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(3U, erase_log[1].Sector);
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief An H743 keeps to sectors 6 and 7 of bank 2, and writes whole flash words.
 */
void test_h7_the_last_sectors_are_in_bank_2(void)
{
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, 3U);
    counts_clear();
    write_versions(SMALL, 4U, 4U);

    /* 8 bytes of head and 20 of data, in one 32 byte flash word. */
    TEST_ASSERT_EQUAL_INT(1, programs);

    write_versions(SMALL, 5U, slots_per_page(SMALL) + 1U);
    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_2, erase_log[0].Banks);
    TEST_ASSERT_EQUAL_UINT32(7U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(FLASH_VOLTAGE_RANGE_3, erase_log[0].VoltageRange);
}

/*****************************************************************************************************/
/**
 * @brief Two sectors either side of the banks are each erased in their own bank.
 */
void test_h7_sectors_either_side_of_the_banks(void)
{
    test_ee_address = FLASH_BASE + 0xE0000U;
    pages_expect(test_ee_address, 0x20000U);

    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_init(data, SMALL));
    write_versions(SMALL, 1U, slots_per_page(SMALL) + 1U);

    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_1, erase_log[0].Banks);
    TEST_ASSERT_EQUAL_UINT32(7U, erase_log[0].Sector);
    TEST_ASSERT_EQUAL_UINT32(FLASH_BANK_2, erase_log[1].Banks);
    TEST_ASSERT_EQUAL_UINT32(0U, erase_log[1].Sector);
}
#endif

/*****************************************************************************************************/
/**
 * @brief Run every test.
 *
 * @return 0 when every test passed.
 */
int main(void)
{
    UNITY_BEGIN();

    /* First: only the first ee_init() of a run asks for a mutex. */
    RUN_TEST(test_a_mutex_that_cannot_be_made_is_reported);
    RUN_TEST(test_init_makes_one_mutex);
    RUN_TEST(test_calls_after_a_failed_init_are_refused);
    RUN_TEST(test_a_mutex_held_elsewhere_times_out);
    RUN_TEST(test_a_refused_mutex_is_reported);
    RUN_TEST(test_every_call_gives_the_mutex_back);
    RUN_TEST(test_the_mutex_wait_is_the_configured_one);
    RUN_TEST(test_null_data_is_caught_by_assert);
    RUN_TEST(test_capacity_is_a_page_less_its_headers);
    RUN_TEST(test_the_capacity_fits_and_one_more_does_not);
    RUN_TEST(test_a_flash_of_one_page_is_refused);
    RUN_TEST(test_the_first_page_is_never_taken);
    RUN_TEST(test_nothing_written_reads_empty_and_leaves_the_data);
    RUN_TEST(test_a_write_survives_a_reset);
    RUN_TEST(test_unchanged_data_writes_nothing);
    RUN_TEST(test_writes_append_without_an_erase);
    RUN_TEST(test_copies_fill_a_page_to_its_last_byte);
    RUN_TEST(test_a_full_page_moves_to_the_other);
    RUN_TEST(test_the_pages_wear_evenly);
    RUN_TEST(test_only_the_last_two_pages_are_touched);
    RUN_TEST(test_the_flash_is_locked_after_every_call);
    RUN_TEST(test_the_layout_on_flash_is_as_documented);
    RUN_TEST(test_a_grown_size_reads_the_old_front);
    RUN_TEST(test_a_shrunk_size_reads_what_fits);
    RUN_TEST(test_a_new_size_starts_a_page_and_survives_a_reset);
    RUN_TEST(test_format_forgets_everything);
    RUN_TEST(test_a_refused_write_is_reported_and_the_next_works);
    RUN_TEST(test_a_wrong_read_back_is_reported);
    RUN_TEST(test_a_refused_erase_is_reported_and_the_old_copy_stays);
    RUN_TEST(test_the_page_with_the_newest_copy_is_never_erased);
#if defined(STALE_ERRORS)
    RUN_TEST(test_stale_error_flags_do_not_fail_the_first_write);
#endif
    RUN_TEST(test_a_damaged_newest_copy_gives_the_one_before);
    RUN_TEST(test_a_page_header_cut_short_is_ignored);
    RUN_TEST(test_a_reset_carries_on_where_it_left_off);
    RUN_TEST(test_a_page_without_the_magic_is_ignored);
#if defined(ECC_NMI) || defined(ECC_FAULT)
    RUN_TEST(test_an_ecc_error_in_the_newest_copy_gives_the_one_before);
    RUN_TEST(test_an_ecc_error_in_a_page_header_ignores_the_page);
    RUN_TEST(test_an_ecc_error_found_by_a_read_is_reported);
    RUN_TEST(test_an_ecc_error_makes_unchanged_data_written_again);
    RUN_TEST(test_an_erased_looking_slot_with_an_ecc_error_is_passed_over);
    RUN_TEST(test_a_write_that_reads_back_with_an_ecc_error_is_reported);
    RUN_TEST(test_a_page_header_that_reads_back_with_an_ecc_error_is_reported);
    RUN_TEST(test_an_erase_that_leaves_an_ecc_error_is_reported);
#endif
#if defined(ECC_NMI)
    RUN_TEST(test_an_nmi_while_ee_is_idle_is_not_taken);
    RUN_TEST(test_a_stale_ecc_flag_does_not_hide_a_good_copy);
    RUN_TEST(test_an_ecc_flag_that_raised_no_nmi_still_counts);
#if defined(TEST_FAMILY_G4)
    RUN_TEST(test_g4_an_ecc_error_in_the_upper_half_is_taken);
#endif
#else
    RUN_TEST(test_ee_nmi_takes_nothing_here);
#endif
#if defined(ECC_FAULT)
    RUN_TEST(test_h7_fault_masking_is_put_back);
#endif
    RUN_TEST(test_a_power_cut_at_any_point_keeps_the_old_or_the_new);
#if defined(TEST_ADDRESS)
    RUN_TEST(test_an_address_off_a_page_is_refused);
    RUN_TEST(test_an_address_outside_the_flash_is_refused);
    RUN_TEST(test_the_pages_at_the_address_are_the_ones_used);
#endif
#if defined(TEST_FAMILY_G4)
    RUN_TEST(test_g4_the_last_pages_are_in_bank_2);
    RUN_TEST(test_g4_one_bank_has_4k_pages);
#if defined(TEST_ADDRESS)
    RUN_TEST(test_g4_pages_either_side_of_the_banks);
    RUN_TEST(test_g4_an_address_between_the_banks_is_refused);
#endif
    RUN_TEST(test_g4_a_smaller_chip);
#endif
#if defined(TEST_FAMILY_H5)
    RUN_TEST(test_h5_the_last_sectors_are_in_bank_2);
    RUN_TEST(test_h5_swapped_banks_are_erased_by_their_own_name);
    RUN_TEST(test_h5_sectors_either_side_of_the_banks);
#endif
#if defined(TEST_FAMILY_F4)
    RUN_TEST(test_f4_2mb_uses_sectors_22_and_23);
    RUN_TEST(test_f4_1mb_uses_sectors_10_and_11);
    RUN_TEST(test_f4_1mb_in_two_banks_uses_sectors_18_and_19);
    RUN_TEST(test_f4_swapped_banks_use_sectors_10_and_11);
    RUN_TEST(test_f4_small_sectors_at_the_start);
    RUN_TEST(test_f4_sectors_of_two_sizes);
    RUN_TEST(test_f4_sectors_of_64_and_128_kb);
    RUN_TEST(test_f4_sectors_either_side_of_1mb);
    RUN_TEST(test_f4_an_address_inside_a_sector_is_refused);
#endif
#if defined(TEST_FAMILY_L0)
    RUN_TEST(test_l0_pages_of_128_bytes_erased_to_0);
    RUN_TEST(test_l0_one_copy_a_page);
#endif
#if defined(TEST_FAMILY_H7)
    RUN_TEST(test_h7_the_last_sectors_are_in_bank_2);
    RUN_TEST(test_h7_1mb_has_a_gap_between_the_banks);
    RUN_TEST(test_h7_sectors_either_side_of_the_banks);
#endif

    return UNITY_END();
}

/*
 * ****************************************************************************************************
 * Private function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Note something a real flash would refuse or get wrong. The test then fails.
 *
 * @param[in] what  What it was.
 */
static void flash_fault(const char *what)
{
    if (faults == 0)
    {
        fault = what;
    }

    faults++;

    TEST_FAIL_MESSAGE(what);
}

/*****************************************************************************************************/
/**
 * @brief Whether the family in the test has ECC on its flash.
 *
 * @return true for a G4, H5 or H7.
 */
static bool ecc_family(void)
{
#if defined(ECC_NMI) || defined(ECC_FAULT)
    return true;
#else
    return false;
#endif
}

/*****************************************************************************************************/
/**
 * @brief Raise a double ECC error if a read takes in a step with a broken ECC, once a read as the flash does.
 *
 * @param[in] address  Where the read starts.
 * @param[in] size     Its bytes.
 */
static void ecc_check(uint32_t address, uint32_t size)
{
    uint32_t step = 0U;

    for (step = (address - FLASH_BASE) / STEP; (size > 0U) && (step <= ((address - FLASH_BASE + size - 1U) / STEP));
         step++)
    {
        if (broken[step] != 0U)
        {
            ecc_raise(FLASH_BASE + (step * STEP));
            break;
        }
    }
}

/*****************************************************************************************************/
/**
 * @brief What the flash does on a double ECC error: an NMI, a bus fault, or nothing.
 *
 * @param[in] address  The step with the error.
 */
static void ecc_raise(uint32_t address)
{
    ecc_errors++;
    ecc_total++;

#if defined(ECC_NMI)
    /* A G4 with one bank reads 128 bits at a time, and flags an error in the
       upper half apart. */
#if defined(TEST_FAMILY_G4)
    ECC_FLAGS |= (((test_flash_regs.OPTR & FLASH_OPTR_DBANK) == 0U) && ((address & 0x8U) != 0U))
                     ? FLASH_ECCR_ECCD2
                     : FLASH_ECCR_ECCD;
#else
    (void)address;
    ECC_FLAGS |= FLASH_ECCR_ECCD;
#endif

    if (nmi_works)
    {
        /* The NMI, at once: NMI_Handler calls ee_nmi() first, as the README
           says. If it does not take it, the handler would never return. */
        nmis++;

        if (!ee_nmi())
        {
            flash_fault("an ECC NMI ee_nmi() did not take: NMI_Handler would never return");
        }

        if (ECC_FLAGS != 0U)
        {
            flash_fault("ee_nmi() left the ECC flag set: the NMI would come straight back");
        }
    }
#elif defined(ECC_FAULT)
    /* A bus fault, unless the core is told to ignore it. */
    if ((faultmask == 0U) || ((test_scb.CCR & SCB_CCR_BFHFNMIGN_Msk) == 0U))
    {
        flash_fault("a bus fault from an ECC error: ee read the flash without guarding against it");
    }

    if (address >= (FLASH_BASE + bank2_start()))
    {
        test_flash_regs.SR2 |= FLASH_FLAG_DBECCERR_BANK2 & 0x7FFFFFFFU;
    }
    else
    {
        test_flash_regs.SR |= FLASH_FLAG_DBECCERR_BANK1;
    }
#else
    (void)address;
#endif
}

#if defined(ECC_NMI) || defined(ECC_FAULT)
/*****************************************************************************************************/
/**
 * @brief Give the step at an address a broken ECC, leaving its bytes as they are.
 *
 * @param[in] address  An address in the step.
 */
static void break_step(uint32_t address)
{
    broken[(address - FLASH_BASE) / STEP] = 1U;
}
#endif

/*****************************************************************************************************/
/**
 * @brief Bytes of flash the chip in the test has.
 *
 * @return Bytes.
 */
static uint32_t flash_real(void)
{
#if defined(TEST_FAMILY_F4)
    return (uint32_t)test_flash_size_kb * 1024U;
#else
    return test_flash_size;
#endif
}

/*****************************************************************************************************/
/**
 * @brief Where this family's second bank starts, as its reference manual has it.
 *
 * @return Bytes from the start of the flash, 0 with one bank.
 */
static uint32_t bank2_start(void)
{
#if defined(TEST_FAMILY_G4)
    /* At 256 KB on every G474, whatever it has before it. */
    return ((test_flash_regs.OPTR & FLASH_OPTR_DBANK) != 0U) ? 0x40000U : 0U;
#elif defined(TEST_FAMILY_H7)
    /* At 1 MB on every H743. */
    return 0x100000U;
#elif defined(TEST_FAMILY_H5)
    return flash_real() / 2U;
#elif defined(TEST_FAMILY_F4)
    return ((test_flash_size_kb == 2048U) ||
            ((test_flash_size_kb == 1024U) && ((test_flash_regs.OPTCR & FLASH_OPTCR_DB1M) != 0U)))
               ? (flash_real() / 2U)
               : 0U;
#else
    return 0U;
#endif
}

/*****************************************************************************************************/
/**
 * @brief Bytes from the start of the flash to its end, with what lies between the banks.
 *
 * @return Bytes.
 */
static uint32_t flash_bytes(void)
{
    return (bank2_start() != 0U) ? (bank2_start() + (flash_real() / 2U)) : flash_real();
}

/*****************************************************************************************************/
/**
 * @brief Whether any of a range is between the two banks, where a smaller chip has no flash.
 *
 * @param[in] offset  Bytes from the start of the flash.
 * @param[in] size    Bytes.
 * @return true when some of it is.
 */
static bool in_gap(uint32_t offset, uint32_t size)
{
    return (bank2_start() > (flash_real() / 2U)) && (offset < bank2_start()) &&
           ((offset + size) > (flash_real() / 2U));
}

/*****************************************************************************************************/
/**
 * @brief Note the lowest and highest address ee has changed.
 *
 * @param[in] address  Where.
 * @param[in] size     Bytes.
 */
static void flash_touch(uint32_t address, uint32_t size)
{
    if (address < touched_low)
    {
        touched_low = address;
    }

    if ((address + size - 1U) > touched_high)
    {
        touched_high = address + size - 1U;
    }
}

/*****************************************************************************************************/
/**
 * @brief Make the flash new again, quickly: only what ee changed is erased.
 */
static void flash_fresh(void)
{
    if (touched_low <= touched_high)
    {
        memset(&flash[touched_low - FLASH_BASE], ERASED, touched_high - touched_low + 1U);
        memset(&broken[(touched_low - FLASH_BASE) / STEP], 0, ((touched_high - touched_low) / STEP) + 1U);
    }

    touched_low  = 0xFFFFFFFFU;
    touched_high = 0U;
}

/*****************************************************************************************************/
/**
 * @brief Forget what happened so far, so a test counts only what comes next.
 */
static void counts_clear(void)
{
    ops           = 0;
    programs      = 0;
    ecc_errors    = 0;
    nmis          = 0;
    erases        = 0;
    faults        = 0;
    fault         = NULL;
    mutex_creates = 0;
    mutex_takes   = 0;
    mutex_gives   = 0;

    memset(erase_counts, 0, sizeof(erase_counts));
    memset(erase_log, 0, sizeof(erase_log));
    memset(erase_log_at, 0, sizeof(erase_log_at));
    memset(erase_ops, 0, sizeof(erase_ops));
}

/*****************************************************************************************************/
/**
 * @brief The next of a run of numbers that look random, the same run every time.
 *
 * @return A number.
 */
static uint32_t rng(void)
{
    rng_state = (rng_state * 1664525U) + 1013904223U;

    return rng_state >> 8U;
}

/*****************************************************************************************************/
/**
 * @brief Where an erase falls, worked out as this family's flash would from what the HAL was given.
 *
 * @param[in]  erase  What the HAL was given.
 * @param[out] start  Where the page or sector starts.
 * @param[out] size   Its bytes.
 * @return Whether this family has such a page or sector.
 */
static bool erase_area(const FLASH_EraseInitTypeDef *erase, uint32_t *start, uint32_t *size)
{
    bool ok = false;

#if defined(TEST_FAMILY_G4)
    uint32_t bank_size = test_flash_size / 2U;

    if ((erase->TypeErase == FLASH_TYPEERASE_PAGES) && (erase->NbPages == 1U))
    {
        if ((test_flash_regs.OPTR & FLASH_OPTR_DBANK) != 0U)
        {
            /* Two banks of 2 KB pages, each numbered from 0, by a 7 bit field. */
            *size  = 0x800U;
            *start = FLASH_BASE + ((erase->Banks == FLASH_BANK_2) ? bank2_start() : 0U) + (erase->Page * 0x800U);
            ok     = ((erase->Banks == FLASH_BANK_1) || (erase->Banks == FLASH_BANK_2)) &&
                     (erase->Page < (bank_size / 0x800U)) && (erase->Page < 128U);
        }
        else
        {
            /* One bank of 4 KB pages: the bank is not looked at. */
            *size  = 0x1000U;
            *start = FLASH_BASE + (erase->Page * 0x1000U);
            ok     = (erase->Page < (test_flash_size / 0x1000U));
        }
    }
#elif defined(TEST_FAMILY_H5) || defined(TEST_FAMILY_H7)
    uint32_t bank_size = test_flash_size / 2U;

    bool     second    = (erase->Banks == FLASH_BANK_2);

#if defined(TEST_FAMILY_H5)
    /* An erase names the bank as it was before the two changed places. */
    second = (second != ((test_flash_regs.OPTSR_CUR & FLASH_OPTSR_SWAP_BANK) != 0U));
#endif
    *size  = ERASE_GRAIN;
    *start = FLASH_BASE + (second ? bank2_start() : 0U) + (erase->Sector * ERASE_GRAIN);
    ok     = (erase->TypeErase == FLASH_TYPEERASE_SECTORS) && (erase->NbSectors == 1U) &&
             ((erase->Banks == FLASH_BANK_1) || (erase->Banks == FLASH_BANK_2)) &&
             (erase->Sector < (bank_size / ERASE_GRAIN));
#if defined(TEST_FAMILY_H7)
    ok = ok && (erase->VoltageRange == FLASH_VOLTAGE_RANGE_3);
#endif
#elif defined(TEST_FAMILY_F4)
    /* The sectors of an F429: from 0 in the first bank and from 12 in the
       second, each bank as 4 of 16 KB, 1 of 64 KB, and the rest of 128 KB. The
       numbers stay with the banks when those change places. */
    uint32_t sector = erase->Sector;
    uint32_t base   = FLASH_BASE;

    ok = (erase->TypeErase == FLASH_TYPEERASE_SECTORS) && (erase->NbSectors == 1U) &&
         (erase->VoltageRange == VOLTAGE_RANGE) && (sector < 24U);

    if ((sector >= 12U) != (((test_syscfg.MEMRMP & SYSCFG_MEMRMP_UFB_MODE) != 0U) && (bank2_start() != 0U)))
    {
        base += bank2_start();
    }

    if (sector >= 12U)
    {
        ok      = ok && (bank2_start() != 0U);
        sector -= 12U;
    }

    /* A bank of 512 KB stops at its eighth sector. */
    ok = ok && ((bank2_start() != 0x80000U) || (sector < 8U));

    if (sector < 4U)
    {
        *start = base + (sector * 0x4000U);
        *size  = 0x4000U;
    }
    else if (sector == 4U)
    {
        *start = base + 0x10000U;
        *size  = 0x10000U;
    }
    else
    {
        *start = base + 0x20000U + ((sector - 5U) * 0x20000U);
        *size  = 0x20000U;
    }
#else
    *start = erase->PageAddress;
    *size  = FLASH_PAGE_SIZE;
    ok     = (erase->TypeErase == FLASH_TYPEERASE_PAGES) && (erase->NbPages == 1U) &&
             ((erase->PageAddress % FLASH_PAGE_SIZE) == 0U) && (erase->PageAddress >= FLASH_BASE);
#endif

    return ok && ((*start + *size) <= (FLASH_BASE + flash_bytes())) && !in_gap(*start - FLASH_BASE, *size);
}

/*****************************************************************************************************/
/**
 * @brief The bank an address is in, for the error flags of an H7.
 *
 * @param[in] address  An address in the flash.
 * @return 1 or 2.
 */
static uint32_t erase_bank(uint32_t address)
{
    return (address >= (FLASH_BASE + bank2_start())) ? 2U : 1U;
}

/*****************************************************************************************************/
/**
 * @brief Whether error flags were left set, which makes the HAL refuse, clearing them, as it does.
 *
 * @param[in] address  Where the HAL was asked to work.
 * @return true when refused.
 */
static bool stale_errors(uint32_t address)
{
    bool stale = false;

#if defined(TEST_FAMILY_H7)
    if ((erase_bank(address) == 2U) && (test_flash_regs.SR2 != 0U))
    {
        test_flash_regs.SR2 = 0U;
        stale               = true;
    }
    else if ((erase_bank(address) == 1U) && (test_flash_regs.SR != 0U))
    {
        test_flash_regs.SR = 0U;
        stale              = true;
    }
#else
    (void)address;
    (void)erase_bank;

    if (test_flash_regs.SR != 0U)
    {
        test_flash_regs.SR = 0U;
        stale              = true;
    }
#endif

    return stale;
}

/*****************************************************************************************************/
/**
 * @brief Write one step, as a real flash would, or refuse it.
 *
 * @param[in] type     The TypeProgram the HAL was given.
 * @param[in] address  Where.
 * @param[in] bytes    STEP bytes.
 * @return HAL_OK, or HAL_ERROR.
 */
static HAL_StatusTypeDef program(uint32_t type, uint32_t address, const uint8_t *bytes)
{
    HAL_StatusTypeDef status = HAL_ERROR;
    uint32_t          offset = address - FLASH_BASE;
    uint32_t          i      = 0U;
    bool              erased = true;

    if (type != PROGRAM_TYPE)
    {
        flash_fault("written with the wrong TypeProgram");
    }
    else if (!unlocked)
    {
        flash_fault("written while locked");
    }
    else if (((address % STEP) != 0U) || (address < FLASH_BASE) || ((offset + STEP) > flash_bytes()) ||
             in_gap(offset, STEP))
    {
        flash_fault("written off a step boundary or outside the flash");
    }
    else if (stale_errors(address))
    {
        /* Refused, the flags cleared, as the HAL does. */
    }
    else
    {
        for (i = 0U; i < STEP; i++)
        {
            erased = erased && (flash[offset + i] == ERASED);
        }

        if (!erased)
        {
            flash_fault("a step written twice without an erase");
        }

        if (broken[offset / STEP] != 0U)
        {
            flash_fault("a step with a broken ECC written without an erase");
        }

        programs++;
        ops++;
        flash_touch(address, STEP);

        if (ops == cut_at)
        {
            /* Half written: each bit that was to change has or has not, and
               on a family with ECC the step may be left with a broken one,
               even where its bits read as erased. */
            for (i = 0U; i < STEP; i++)
            {
                flash[offset + i] = (uint8_t)(bytes[i] ^ ((uint8_t)rng() & (bytes[i] ^ ERASED)));
            }

            broken[offset / STEP] = (uint8_t)(ecc_family() && ((rng() & 1U) != 0U));

            longjmp(power_lost, 1);
        }

        if ((programs != fail_program_at) &&
            !(fail_slots && (((address - pages_at) % pages_size) >= UNIT)))
        {
            memcpy(&flash[offset], bytes, STEP);

            /* The first byte of data, in whichever step holds it. */
            if (programs == corrupt_program_at)
            {
                flash[offset + (HEAD % STEP)] ^= 0x01U;
            }

            /* Written right, but with a broken ECC. */
            if (programs == break_program_at)
            {
                broken[offset / STEP] = 1U;
            }

            status = HAL_OK;
        }
    }

    return status;
}

/*****************************************************************************************************/
/**
 * @brief Make the next call expect assert_param to stop it.
 *
 * Used as "if (!assert_stops(0)) { call; }": the call runs once, and when its
 * assert fires, control comes back here returning true.
 *
 * @param[in] which  Unused, so a test can tell its asserts apart in a debugger.
 * @return false the first time, true when the assert jumped back.
 */
static bool assert_stops(int which)
{
    (void)which;

    assert_expected = true;

    return (setjmp(assert_return) != 0);
}

/*****************************************************************************************************/
/**
 * @brief The size of the last page or sector of the flash in the test.
 *
 * @return Bytes.
 */
static uint32_t page_default(void)
{
#if defined(TEST_FAMILY_G4)
    return ((test_flash_regs.OPTR & FLASH_OPTR_DBANK) != 0U) ? 0x800U : 0x1000U;
#elif defined(TEST_FAMILY_F4)
    return 0x20000U;
#elif defined(TEST_FAMILY_L0)
    return FLASH_PAGE_SIZE;
#else
    return ERASE_GRAIN;
#endif
}

/*****************************************************************************************************/
/**
 * @brief Say which two pages the test expects ee to use.
 *
 * @param[in] first  Where the first starts.
 * @param[in] size   The size of each.
 */
static void pages_expect(uint32_t first, uint32_t size)
{
    pages_at   = first;
    pages_size = size;
}

/*****************************************************************************************************/
/**
 * @brief Expect the last two pages of the flash, as ee takes them without EE_ADDRESS.
 */
static void pages_default(void)
{
    pages_expect(FLASH_BASE + flash_bytes() - (2U * page_default()), page_default());
}

/*****************************************************************************************************/
/**
 * @brief Bytes one copy takes in flash.
 *
 * @param[in] size  Bytes of data.
 * @return Bytes, whole units.
 */
static uint32_t slot_of(uint32_t size)
{
    return ((HEAD + size + UNIT - 1U) / UNIT) * UNIT;
}

/*****************************************************************************************************/
/**
 * @brief How many copies fit in one of the expected pages.
 *
 * @param[in] size  Bytes of data.
 * @return Copies.
 */
static uint32_t slots_per_page(uint32_t size)
{
    return (pages_size - UNIT) / slot_of(size);
}

/*****************************************************************************************************/
/**
 * @brief The capacity of a page of some size.
 *
 * @param[in] page  Its bytes.
 * @return Bytes of data.
 */
static uint32_t capacity_of(uint32_t page)
{
    uint32_t capacity = page - UNIT - HEAD;

    return (capacity > SIZE_LIMIT) ? SIZE_LIMIT : capacity;
}

/*****************************************************************************************************/
/**
 * @brief Fill data that differs from one version to the next in every byte that can.
 *
 * @param[out] buffer   Where.
 * @param[in]  size     Bytes.
 * @param[in]  version  Which version.
 */
static void fill(uint8_t *buffer, uint32_t size, uint32_t version)
{
    uint32_t state = (version * 2654435761U) + 1U;
    uint32_t i     = 0U;

    for (i = 0U; i < size; i++)
    {
        state     = (state * 1103515245U) + 12345U;
        buffer[i] = (uint8_t)((state >> 16U) ^ version);
    }
}

/*****************************************************************************************************/
/**
 * @brief Start ee again as a reset would: the power back, the flash locked, the mutex free.
 *
 * @param[in] size  The size of data the program starts with.
 * @return What ee_init() returned.
 */
static ee_err_t reboot(uint32_t size)
{
    cut_at     = 0;
    mutex_held = 0;
    unlocked   = false;

    return ee_init(data, size);
}

/*****************************************************************************************************/
/**
 * @brief A word of the flash, lowest byte first.
 *
 * @param[in] address  Where.
 * @return The word.
 */
static uint32_t word_at(uint32_t address)
{
    uint32_t word = 0U;

    memcpy(&word, &flash[address - FLASH_BASE], sizeof(word));

    return word;
}

/*****************************************************************************************************/
/**
 * @brief The CRC-32 of Ethernet and zip, a bit at a time, to check ee's against.
 *
 * @param[in] bytes  The bytes.
 * @param[in] size   How many.
 * @return The CRC.
 */
static uint32_t crc32_ref(const uint8_t *bytes, uint32_t size)
{
    uint32_t crc = 0xFFFFFFFFU;
    uint32_t i   = 0U;
    uint32_t bit = 0U;

    for (i = 0U; i < size; i++)
    {
        crc ^= bytes[i];

        for (bit = 0U; bit < 8U; bit++)
        {
            crc = (crc >> 1U) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }

    return ~crc;
}

/*****************************************************************************************************/
/**
 * @brief How many times the page or sector at an address was erased.
 *
 * @param[in] address  Where it starts.
 * @return Erases.
 */
static int erases_of(uint32_t address)
{
    return erase_counts[(address - FLASH_BASE) / ERASE_GRAIN];
}

/*****************************************************************************************************/
/**
 * @brief Write one version of the data after another, each of which has to work.
 *
 * @param[in] size   Bytes of data.
 * @param[in] first  The first version.
 * @param[in] last   The last.
 */
static void write_versions(uint32_t size, uint32_t first, uint32_t last)
{
    uint32_t version = 0U;

    for (version = first; version <= last; version++)
    {
        fill(data, size, version);
        TEST_ASSERT_EQUAL_INT_MESSAGE(EE_ERR_NONE, ee_write(), "a write failed");
    }
}

/*****************************************************************************************************/
/**
 * @brief Reset, read, and check the data is one version.
 *
 * @param[in] size     Bytes of data.
 * @param[in] version  The version it has to be.
 */
static void read_expect(uint32_t size, uint32_t version)
{
    memset(data, 0x5A, size);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(size));
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_read());

    fill(expect, size, version);
    TEST_ASSERT_EQUAL_MEMORY(expect, data, size);
}

/*****************************************************************************************************/
/**
 * @brief Write versions until the power goes at one erase or write, then check what a reset finds.
 *
 * @param[in] size      Bytes of data.
 * @param[in] versions  Versions to write.
 * @param[in] cut       The erase or write the power goes at, counted from 1.
 */
static void power_cut_once(uint32_t size, uint32_t versions, int cut)
{
    volatile uint32_t done    = 0U;
    uint32_t          version = 0U;
    ee_err_t          err     = EE_ERR_NONE;

    flash_fresh();
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(size));
    counts_clear();
    cut_at = cut;

    if (setjmp(power_lost) == 0)
    {
        for (version = 1U; version <= versions; version++)
        {
            fill(data, size, version);
            TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, ee_write());
            done = version;
        }

        TEST_FAIL_MESSAGE("the power was never cut");
    }

    /* The power is back. The data is the version before, or the one that
       was being written. */
    memset(data, 0x5A, size);
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(size));
    err = ee_read();

    if (err == EE_ERR_EMPTY)
    {
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0U, done, "a power cut lost what was written");
    }
    else
    {
        TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, err);
        fill(expect, size, done);

        if ((done == 0U) || (memcmp(expect, data, size) != 0))
        {
            fill(expect, size, done + 1U);
            TEST_ASSERT_EQUAL_MEMORY_MESSAGE(expect, data, size, "a power cut left neither old nor new");
        }
    }

    /* And writing goes on from there. */
    write_versions(size, done + 2U, done + 2U + (2U * slots_per_page(size)));
    read_expect(size, done + 2U + (2U * slots_per_page(size)));
    TEST_ASSERT_EQUAL_INT(0, faults);
}

/*****************************************************************************************************/
/**
 * @brief Cut the power at every erase and write of a run, or as many as are worth the time.
 *
 * @param[in] size  Bytes of data.
 */
static void power_cut_all(uint32_t size)
{
    uint32_t versions = (3U * slots_per_page(size)) + 2U;
    int      total    = 0;
    int      stride   = 0;
    int      cut      = 0;
    int      near[LOG_MAX];
    int      nears    = 0;
    int      i        = 0;
    bool     try_it   = false;

    /* A run with no cut, to count the erases and writes and see where the
       erases fall. */
    flash_fresh();
    TEST_ASSERT_EQUAL_INT(EE_ERR_NONE, reboot(size));
    counts_clear();
    write_versions(size, 1U, versions);

    total  = ops;
    stride = (total / CUT_TRIES) + 1;
    nears  = (erases < (int)LOG_MAX) ? erases : (int)LOG_MAX;
    memcpy(near, erase_ops, sizeof(near));

    for (cut = 1; cut <= total; cut++)
    {
        try_it = ((cut % stride) == 0);

        for (i = 0; i < nears; i++)
        {
            try_it = try_it || ((cut >= (near[i] - 2)) && (cut <= (near[i] + (int)(UNIT / STEP) + 2)));
        }

        if (try_it)
        {
            power_cut_once(size, versions, cut);
        }
    }
}
