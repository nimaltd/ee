/**
 * @file        ee.c
 * @brief       EEPROM emulation in the internal flash of an STM32, safe across a power cut.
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
 */

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include "ee.h"
#include <stdbool.h>
#include <string.h>

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

/* How each family erases and programs its flash, read from its own HAL:
     EE_STEP              bytes one HAL_FLASH_Program() writes
     EE_PROGRAM_TYPE      the TypeProgram for that
     EE_DATA_BY_ADDRESS   the HAL takes the address of the data, not a value
     EE_DATA_32           the HAL takes the value as a uint32_t
     EE_ERASE_BY_ADDRESS  pages are erased by their address
     EE_ERASE_BY_PAGE     pages are erased by their number
     EE_ERASE_BY_SECTOR   sectors are erased by their number
     EE_BANKS             the erase names a bank
     EE_SECTOR_MAP        sectors come in three sizes, 16 or 32 KB at the start
     EE_VOLTAGE_RANGE     the erase states the supply voltage
     EE_ERASED            what an erased byte reads as */
#if defined(STM32F0) || defined(STM32F1) || defined(STM32F3)
#define EE_STEP                     8U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_DOUBLEWORD
#define EE_ERASE_BY_ADDRESS
#elif defined(STM32F2) || defined(STM32F4) || defined(STM32F7)
/* As much at a time as the supply allows, which CubeMX puts in VDD_VALUE: a
   word from 2.7 V, half of one from 2.1 V, and a byte below. A double word
   would need an external programming voltage. */
#define EE_STEP                     ((VDD_VALUE >= 2700U) ? 4U : ((VDD_VALUE >= 2100U) ? 2U : 1U))
#define EE_PROGRAM_TYPE             ((VDD_VALUE >= 2700U) ? FLASH_TYPEPROGRAM_WORD :                         \
                                     ((VDD_VALUE >= 2100U) ? FLASH_TYPEPROGRAM_HALFWORD : FLASH_TYPEPROGRAM_BYTE))
#define EE_ERASE_BY_SECTOR
#define EE_SECTOR_MAP
#define EE_VOLTAGE_RANGE            ((VDD_VALUE >= 2700U) ? FLASH_VOLTAGE_RANGE_3 :                          \
                                     ((VDD_VALUE >= 2100U) ? FLASH_VOLTAGE_RANGE_2 : FLASH_VOLTAGE_RANGE_1))
#elif defined(STM32L0) || defined(STM32L1)
/* The only flash that erases to 0 rather than 0xFF. */
#define EE_STEP                     4U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_WORD
#define EE_DATA_32
#define EE_ERASE_BY_ADDRESS
#define EE_ERASED                   0x00U
#elif defined(STM32C0) || defined(STM32WB) || defined(STM32WL)
#define EE_STEP                     8U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_DOUBLEWORD
#define EE_ERASE_BY_PAGE
#elif defined(STM32G0) || defined(STM32G4) || defined(STM32L4) || defined(STM32L5) || defined(STM32U0)
#define EE_STEP                     8U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_DOUBLEWORD
#define EE_ERASE_BY_PAGE
#define EE_BANKS
#elif defined(STM32U3)
#define EE_STEP                     8U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_DOUBLEWORD
#define EE_DATA_BY_ADDRESS
#define EE_ERASE_BY_PAGE
#define EE_BANKS
#elif defined(STM32U5) || defined(STM32WBA)
#if defined(FLASH_DOUBLEWORD_SUPPORT)
/* A WBA2x. */
#define EE_STEP                     8U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_DOUBLEWORD
#else
#define EE_STEP                     16U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_QUADWORD
#endif
#define EE_DATA_BY_ADDRESS
#define EE_ERASE_BY_PAGE
#if defined(STM32U5) || defined(FLASH_DBANK_SUPPORT)
/* A WBA names a bank only when it has two. */
#define EE_BANKS
#endif
#elif defined(STM32H5)
#define EE_STEP                     16U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_QUADWORD
#define EE_DATA_BY_ADDRESS
#define EE_ERASE_BY_SECTOR
#define EE_BANKS
#elif defined(STM32H7RS)
#define EE_STEP                     16U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_QUADWORD
#define EE_DATA_BY_ADDRESS
#define EE_ERASE_BY_SECTOR
#elif defined(STM32H7)
#define EE_STEP                     (FLASH_NB_32BITWORD_IN_FLASHWORD * 4U)
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_FLASHWORD
#define EE_DATA_BY_ADDRESS
#define EE_ERASE_BY_SECTOR
#define EE_BANKS
#if defined(FLASH_CR_PSIZE)
/* Not on an H7A3, H7B0 or H7B3, which have no such setting. */
#define EE_VOLTAGE_RANGE            FLASH_VOLTAGE_RANGE_3
#endif
#elif defined(STM32WB0) || defined(STM32WL3)
/* The flash has no lock, and on a WB0 FLASH_BASE is its registers. */
#define EE_STEP                     4U
#define EE_PROGRAM_TYPE             FLASH_TYPEPROGRAM_WORD
#define EE_DATA_32
#define EE_ERASE_BY_PAGE
#define EE_FLASH_START              0x10040000U
#define EE_NO_LOCK
#else
#error "ee does not know this STM32 family yet. Please open an issue at https://github.com/nimaltd/ee"
#endif

#ifndef EE_ERASED
#define EE_ERASED                   0xFFU
#endif

#ifndef EE_FLASH_START
#define EE_FLASH_START              FLASH_BASE
#endif

#if defined(EE_NO_LOCK)
#define EE_UNLOCK()                 do { } while (false)
#define EE_LOCK()                   do { } while (false)
#else
#define EE_UNLOCK()                 (void)HAL_FLASH_Unlock()
#define EE_LOCK()                   (void)HAL_FLASH_Lock()
#endif

/* An erased word, as ee_word() reads it. */
#define EE_ERASED_WORD              ((uint32_t)EE_ERASED * 0x01010101U)

/* Everything ee writes starts on a boundary of this many bytes, and fills
   whole units of it: at least 8, so a header fits in one. Families with ECC
   take each of their steps once, and a unit is never written twice. */
#define EE_UNIT                     ((EE_STEP < 8U) ? 8U : EE_STEP)

/* A power cut while a unit is written can leave it half written, and on a
   family with ECC the flash then reports a double error each time it is read.
   ee reads such a unit once, looking for the newest copy, and passes the copy
   over. What the error does differs:
     EE_ECC_FAULT    an H7 raises a bus fault, which ee turns into a flag
                     while it reads, by ignoring bus faults from loads
     EE_ECC_NMI      most others raise an NMI, which ee_nmi() takes
   EE_ECC_PENDING() says whether the error flag is set, and EE_ECC_ACK()
   clears it. The F0 to F7, L0, L1 and C0 have no such error to handle. */
#if defined(STM32H7) || defined(STM32H7RS)
#define EE_ECC_FAULT
#if defined(FLASH_FLAG_DBECCERR_BANK1) && defined(DUAL_BANK)
#define EE_ECC_PENDING()            ((__HAL_FLASH_GET_FLAG(FLASH_FLAG_DBECCERR_BANK1) != 0) ||                \
                                     (__HAL_FLASH_GET_FLAG(FLASH_FLAG_DBECCERR_BANK2) != 0))
#define EE_ECC_ACK()                do { __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_DBECCERR_BANK1);                  \
                                         __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_DBECCERR_BANK2); } while (false)
#elif defined(FLASH_FLAG_DBECCERR_BANK1)
#define EE_ECC_PENDING()            (__HAL_FLASH_GET_FLAG(FLASH_FLAG_DBECCERR_BANK1) != 0)
#define EE_ECC_ACK()                __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_DBECCERR_BANK1)
#else
#define EE_ECC_PENDING()            (__HAL_FLASH_GET_FLAG(FLASH_FLAG_DBECCERR) != 0)
#define EE_ECC_ACK()                __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_DBECCERR)
#endif
#elif defined(STM32H5)
#define EE_ECC_NMI
#define EE_ECC_PENDING()            (READ_BIT(FLASH->ECCDETR, FLASH_ECCR_ECCD) != 0U)
#define EE_ECC_ACK()                SET_BIT(FLASH->ECCDETR, FLASH_ECCR_ECCD)
#elif defined(FLASH_ECCDR_ECCD)
/* A U3. */
#define EE_ECC_NMI
#define EE_ECC_PENDING()            (READ_BIT(FLASH->ECCDR, FLASH_ECCDR_ECCD) != 0U)
#define EE_ECC_ACK()                SET_BIT(FLASH->ECCDR, FLASH_ECCDR_ECCD)
#elif defined(FLASH_ECC2R_ECCD)
/* A G0B1 or G0C1, with a register for each bank. */
#define EE_ECC_NMI
#define EE_ECC_PENDING()            ((READ_BIT(FLASH->ECCR, FLASH_ECCR_ECCD) != 0U) ||                       \
                                     (READ_BIT(FLASH->ECC2R, FLASH_ECC2R_ECCD) != 0U))
#define EE_ECC_ACK()                do { SET_BIT(FLASH->ECCR, FLASH_ECCR_ECCD);                               \
                                         SET_BIT(FLASH->ECC2R, FLASH_ECC2R_ECCD); } while (false)
#elif defined(FLASH_ECCR_ECCD2)
/* A G4, L4+ or L5, whose second flag is for the upper half of a 128 bit read. */
#define EE_ECC_NMI
#define EE_ECC_PENDING()            (READ_BIT(FLASH->ECCR, FLASH_ECCR_ECCD | FLASH_ECCR_ECCD2) != 0U)
#define EE_ECC_ACK()                SET_BIT(FLASH->ECCR, FLASH_ECCR_ECCD | FLASH_ECCR_ECCD2)
#elif defined(FLASH_ECCR_ECCD)
#define EE_ECC_NMI
#define EE_ECC_PENDING()            (READ_BIT(FLASH->ECCR, FLASH_ECCR_ECCD) != 0U)
#define EE_ECC_ACK()                SET_BIT(FLASH->ECCR, FLASH_ECCR_ECCD)
#endif

/* How long ee_guard_end() waits for the NMI of its last read to be taken. It
   comes within a few cycles, so this is only a bound for a flag that raised no
   NMI at all. */
#define EE_ECC_WAIT                 1000U

/* The size of one page, where every page is the same size. A G4, L4+ or L5
   with its DBANK option off has one bank, of pages twice the size. */
#if defined(EE_SECTOR_MAP)
/* Worked out from the address, see ee_sector(). */
#elif defined(STM32H5) || defined(STM32H7) || defined(STM32H7RS)
#define EE_PAGE_SIZE()              ((uint32_t)FLASH_SECTOR_SIZE)
#elif defined(FLASH_OPTR_DBANK) && defined(FLASH_PAGE_SIZE_128_BITS)
#define EE_WIDE_BANK()              (READ_BIT(FLASH->OPTR, FLASH_OPTR_DBANK) == 0U)
#define EE_PAGE_SIZE()              (EE_WIDE_BANK() ? (uint32_t)FLASH_PAGE_SIZE_128_BITS : (uint32_t)FLASH_PAGE_SIZE)
#else
#define EE_PAGE_SIZE()              ((uint32_t)FLASH_PAGE_SIZE)
#endif

#ifndef EE_WIDE_BANK
#define EE_WIDE_BANK()              (false)
#endif

/* The option that splits a smaller part's flash into two banks. It does
   nothing on the biggest part, which always has two: one bank is only possible
   when its erase can number every page, EE_PAGES_MAX. */
#if defined(FLASH_OPTR_DB1M)
#define EE_SPLIT_OPTION             FLASH_OPTR_DB1M
#elif defined(FLASH_OPTR_DB256K)
#define EE_SPLIT_OPTION             FLASH_OPTR_DB256K
#elif defined(FLASH_OPTR_DUALBANK)
#define EE_SPLIT_OPTION             FLASH_OPTR_DUALBANK
#elif defined(FLASH_OPTR_DUAL_BANK) && defined(STM32WBA)
/* A G0B1 has it too, and its HAL already counts it in FLASH_BANK_SIZE. */
#define EE_SPLIT_OPTION             FLASH_OPTR_DUAL_BANK
#endif

#if defined(FLASH_CR_PNB)
#define EE_PAGES_MAX                ((FLASH_CR_PNB >> FLASH_CR_PNB_Pos) + 1U)
#elif defined(FLASH_NSCR_NSPNB)
#define EE_PAGES_MAX                ((FLASH_NSCR_NSPNB >> FLASH_NSCR_NSPNB_Pos) + 1U)
#elif defined(FLASH_NSCR_PNB)
#define EE_PAGES_MAX                ((FLASH_NSCR_PNB >> FLASH_NSCR_PNB_Pos) + 1U)
#elif defined(FLASH_NSCR1_PNB)
#define EE_PAGES_MAX                ((FLASH_NSCR1_PNB >> FLASH_NSCR1_PNB_Pos) + 1U)
#endif

/* Whether the two banks have changed places in the memory map, by an option or
   by the boot loader. An erase goes on naming them as they were. An H7 has the
   option too, but its registers change places along with the banks. SYSCFG
   needs its clock on to be read, which CubeMX's HAL_MspInit() sees to. */
#if defined(FLASH_OPTR_nSWAP_BANK)
#define EE_SWAPPED()                (READ_BIT(FLASH->OPTR, FLASH_OPTR_nSWAP_BANK) == 0U)
#elif defined(FLASH_OPTR_SWAP_BANK)
#define EE_SWAPPED()                (READ_BIT(FLASH->OPTR, FLASH_OPTR_SWAP_BANK) != 0U)
#elif defined(STM32H5) && defined(FLASH_OPTSR_SWAP_BANK)
#define EE_SWAPPED()                (READ_BIT(FLASH->OPTSR_CUR, FLASH_OPTSR_SWAP_BANK) != 0U)
#elif defined(SYSCFG_MEMRMP_FB_MODE)
#define EE_SWAPPED()                (READ_BIT(SYSCFG->MEMRMP, SYSCFG_MEMRMP_FB_MODE) != 0U)
#elif defined(SYSCFG_MEMRMP_UFB_MODE)
#define EE_SWAPPED()                (READ_BIT(SYSCFG->MEMRMP, SYSCFG_MEMRMP_UFB_MODE) != 0U)
#elif defined(SYSCFG_MEMRMP_SWP_FB)
#define EE_SWAPPED()                (READ_BIT(SYSCFG->MEMRMP, SYSCFG_MEMRMP_SWP_FB) != 0U)
#else
#define EE_SWAPPED()                (false)
#endif

/* The flash size, from the HAL or CMSIS where they have a macro for it,
   otherwise from the register that holds it in KB. */
#if defined(FLASH_SIZE)
#define EE_FLASH_SIZE()             ((uint32_t)(FLASH_SIZE))
#else
#define EE_FLASH_SIZE()             (((uint32_t)(*(const __IO uint16_t *)FLASHSIZE_BASE)) * 1024U)
#endif

/* The smallest sector of an F2, F4 or F7: 32 KB on the F74x to F77x, which
   have 256 KB sectors further on, and 16 KB on every other. An F76x or F77x
   split into two banks has sectors half the size. */
#if defined(FLASH_OPTCR_nDBANK)
#define EE_SECTOR_UNIT              ((READ_BIT(FLASH->OPTCR, FLASH_OPTCR_nDBANK) != 0U) ? 0x8000U : 0x4000U)
#elif defined(STM32F745xx) || defined(STM32F746xx) || defined(STM32F750xx) || defined(STM32F756xx)
#define EE_SECTOR_UNIT              0x8000U
#else
#define EE_SECTOR_UNIT              0x4000U
#endif

/* Error flags an earlier run can leave set, which would make the HAL refuse the
   first erase or write: OPTVERR after power up, PGSERR after a debugger. */
#if defined(FLASH_FLAG_ALL_ERRORS)
#define EE_CLEAR_ERRORS()           __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS)
#elif defined(FLASH_FLAG_ALL_ERRORS_BANK2)
#define EE_CLEAR_ERRORS()           do { __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS_BANK1);               \
                                         __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS_BANK2); } while (false)
#elif defined(FLASH_FLAG_ALL_ERRORS_BANK1)
#define EE_CLEAR_ERRORS()           __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS_BANK1)
#elif defined(FLASH_SR_ERRORS)
#define EE_CLEAR_ERRORS()           (FLASH->SR = FLASH_SR_ERRORS)
#elif defined(STM32F2) || defined(STM32F4)
#define EE_CLEAR_ERRORS()           __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR |               \
                                                           FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR)
#else
#define EE_CLEAR_ERRORS()           do { } while (false)
#endif

/* Marks a page ee has started, in the first word of its first unit. */
#define EE_MAGIC                    0x4545A505U

/* The bytes in front of the data in every copy: its sequence number, then the
   CRC of both. */
#define EE_SLOT_HEAD                8U

/* A size has to fit the page header's 16 bits. */
#define EE_SIZE_MAX                 0xFFFFU

/* Where the flash at an address can be read, and the address of data the HAL
   reads by address. The host tests map both into their model of the flash,
   which also checks the size of every read. */
#ifndef EE_FLASH_AT
#define EE_FLASH_AT(address, size)  ((const uint8_t *)(uintptr_t)(address))
#endif

#ifndef EE_DATA_ADDRESS
#define EE_DATA_ADDRESS(data)       ((uint32_t)(uintptr_t)(data))
#endif

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief One of the two pages ee uses.
 */
typedef struct
{
    uint32_t address; /**< Where the page starts.                       */
    uint32_t size;    /**< Its bytes.                                   */
    uint32_t number;  /**< Page or sector number, for an erase.         */
    uint32_t bank;    /**< Its bank, for an erase that names one.       */
    uint32_t stored;  /**< Data size its header holds, 0 for none.      */
    uint32_t free;    /**< Its first unwritten slot, 0 when it is full. */

} ee_page_t;

/*****************************************************************************************************/
/**
 * @brief Everything ee knows, between calls.
 */
typedef struct
{
    uint8_t      *data;       /**< The user's data.                                 */
    size_t       size;        /**< Its bytes, 0 until ee_init() accepts them.        */
    size_t       capacity;    /**< What ee_capacity() returns once set up.           */
    ee_page_t    page[2];     /**< The two pages.                                   */
    uint32_t     slot;        /**< Bytes of one copy, its head included, in units.  */
    uint32_t     seq;         /**< Sequence number of the newest copy, 0 for none.  */
    uint32_t     newest;      /**< Address of the newest copy.                      */
    uint32_t     newest_size; /**< Bytes of data in it.                             */
    uint8_t      active;      /**< The page the next copy goes to.                   */
    uint8_t      mutex_made;  /**< Whether the mutex exists.                         */
    __IO uint8_t reading;     /**< Set while ee reads its pages, for ee_nmi().      */
    __IO uint8_t ecc;         /**< Set by ee_nmi() for an error in such a read.     */
    osal_mutex_t mutex;       /**< Lets one thread use the flash at a time.          */

} ee_state_t;

/*
 * ****************************************************************************************************
 * Global variables
 * ****************************************************************************************************
*/

static ee_state_t ee_state;

/*
 * ****************************************************************************************************
 * Private function prototypes
 * ****************************************************************************************************
*/

static uint8_t  ee_cache_off(void);
static void     ee_cache_on(uint8_t cached);
static uint32_t ee_guard_begin(void);
static uint8_t  ee_guard_end(uint32_t saved);
static uint32_t ee_bank2(void);
static uint8_t  ee_locate(ee_page_t *page);
#if defined(EE_SECTOR_MAP)
static void     ee_sector(uint32_t address, ee_page_t *page);
#else
static void     ee_number(ee_page_t *page);
#endif
static uint32_t ee_capacity_of(const ee_page_t *page);
static uint32_t ee_slot_size(uint32_t size);
static void     ee_scan(void);
static void     ee_scan_page(uint8_t index);
static uint32_t ee_crc(uint32_t seq, const uint8_t *data, uint32_t size);
static uint8_t  ee_erased(uint32_t address, uint32_t size);
static uint32_t ee_word(uint32_t address);
static uint8_t  ee_holds_newest(uint8_t index);
static ee_err_t ee_start_page(uint8_t index);
static ee_err_t ee_put(uint32_t address);
static uint8_t  ee_program(uint32_t address, const uint8_t *unit);
static uint8_t  ee_erase(const ee_page_t *page);
static void     ee_drop_dcache(uint32_t address, uint32_t size);

/*
 * ****************************************************************************************************
 * Public function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Take the data to keep, and find the last copy of it the flash holds.
 *
 * @param[in,out] data  The data, kept where it is: ee_read() fills it and ee_write() saves it.
 * @param[in]     size  Its bytes, from 1 to ee_capacity().
 * @return EE_ERR_NONE, EE_ERR_INVALID for a size that does not fit or no two pages to use, or
 *         EE_ERR_MUTEX when the RTOS could not create the mutex.
 */
ee_err_t ee_init(void *data, size_t size)
{
    ee_err_t err    = EE_ERR_INVALID;
    uint8_t  cached = 0U;
    uint8_t  found  = 0U;

    assert_param(data != NULL);

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        /* A size of 0 marks ee as not set up, and every other call refuses
           it. It stays 0 until every step below has worked. */
        ee_state.size = 0U;

        /* Where the two pages are, with the cache off: on an H5 or a U5 the
           flash size lives where a cached read faults. */
        cached = ee_cache_off();
        found  = ee_locate(ee_state.page);
        ee_cache_on(cached);

        if (found == 0U)
        {
            break;
        }

        ee_state.capacity = ee_capacity_of(ee_state.page);

        if ((size == 0U) || (size > ee_state.capacity))
        {
            break;
        }

        /* The mutex last, and only once, so a second ee_init() does not leave
           the first one behind in the RTOS. */
        if (ee_state.mutex_made == 0U)
        {
            if (osal_mutex_create(&ee_state.mutex) != OSAL_ERR_NONE)
            {
                err = EE_ERR_MUTEX;
                break;
            }

            ee_state.mutex_made = 1U;
        }

        ee_state.data = (uint8_t *)data;
        ee_state.size = size;
        ee_state.slot = ee_slot_size((uint32_t)size);

        /* Find the newest copy, and where the next one goes, with the cache
           off: no cache line is then ever filled from a unit a power cut left
           half written. */
        cached = ee_cache_off();
        ee_scan();
        ee_cache_on(cached);

        err = EE_ERR_NONE;
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Copy the last copy the flash holds into the data.
 *
 * @return EE_ERR_NONE, EE_ERR_EMPTY when the flash holds none and the data is left as it was,
 *         EE_ERR_FLASH when the copy no longer reads back, EE_ERR_INVALID with no ee_init(), or
 *         EE_ERR_TIMEOUT or EE_ERR_MUTEX from the mutex.
 */
ee_err_t ee_read(void)
{
    ee_err_t   err    = EE_ERR_INVALID;
    osal_err_t lock   = OSAL_ERR_NONE;
    uint32_t   take   = 0U;
    uint32_t   saved  = 0U;
    uint8_t    cached = 0U;

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if (ee_state.size == 0U)
        {
            break;
        }

        /* One thread at a time. Without an RTOS osal takes nothing and this
           always succeeds. */
        lock = osal_mutex_lock(&ee_state.mutex, EE_TIMEOUT_MUTEX_MS);

        if (lock == OSAL_ERR_TIMEOUT)
        {
            /* Another thread kept the flash for the whole wait. */
            err = EE_ERR_TIMEOUT;
            break;
        }

        if (lock != OSAL_ERR_NONE)
        {
            /* Refused outright, such as from an interrupt. */
            err = EE_ERR_MUTEX;
            break;
        }

        err = EE_ERR_NONE;

        /* No break from here on: the mutex is held, and is given back below. */
        if (ee_state.seq == 0U)
        {
            err = EE_ERR_EMPTY;
        }
        else
        {
            /* A copy from before the data grew fills its front, and the rest
               keeps what it held. One from before it shrank gives what still
               fits. */
            take = ((uint32_t)ee_state.size < ee_state.newest_size) ? (uint32_t)ee_state.size
                                                                    : ee_state.newest_size;

            cached = ee_cache_off();
            saved  = ee_guard_begin();
            (void)memcpy(ee_state.data, EE_FLASH_AT(ee_state.newest + EE_SLOT_HEAD, take), take);

            if (ee_guard_end(saved) == 0U)
            {
                err = EE_ERR_FLASH;
            }

            ee_cache_on(cached);
        }

        /* Give the flash back to other threads, error or not. */
        osal_mutex_unlock(&ee_state.mutex);
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Keep the data as it is now. Nothing is written when the newest copy already holds it.
 *
 * @return EE_ERR_NONE, EE_ERR_FLASH when the flash refused or read back wrong, EE_ERR_INVALID with
 *         no ee_init(), or EE_ERR_TIMEOUT or EE_ERR_MUTEX from the mutex.
 */
ee_err_t ee_write(void)
{
    ee_err_t   err    = EE_ERR_INVALID;
    osal_err_t lock   = OSAL_ERR_NONE;
    uint8_t    cached = 0U;
    uint8_t    same   = 0U;
    uint8_t    other  = 0U;
    uint32_t   saved  = 0U;
    ee_page_t *page   = NULL;

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if (ee_state.size == 0U)
        {
            break;
        }

        /* One thread at a time. Without an RTOS osal takes nothing and this
           always succeeds. */
        lock = osal_mutex_lock(&ee_state.mutex, EE_TIMEOUT_MUTEX_MS);

        if (lock == OSAL_ERR_TIMEOUT)
        {
            /* Another thread kept the flash for the whole wait. */
            err = EE_ERR_TIMEOUT;
            break;
        }

        if (lock != OSAL_ERR_NONE)
        {
            /* Refused outright, such as from an interrupt. */
            err = EE_ERR_MUTEX;
            break;
        }

        err = EE_ERR_NONE;

        /* No break from here on: the mutex is held, and is given back below. */
        cached = ee_cache_off();

        /* Unchanged data costs the flash nothing. A newest copy that no longer
           reads back counts as changed. */
        if ((ee_state.seq != 0U) && (ee_state.newest_size == (uint32_t)ee_state.size))
        {
            saved = ee_guard_begin();
            same  = (memcmp(EE_FLASH_AT(ee_state.newest + EE_SLOT_HEAD, ee_state.size), ee_state.data,
                            ee_state.size) == 0) ? 1U : 0U;

            if (ee_guard_end(saved) == 0U)
            {
                same = 0U;
            }
        }

        if (same == 0U)
        {
            EE_UNLOCK();
            EE_CLEAR_ERRORS();

            page = &ee_state.page[ee_state.active];

            /* The page in use is full, or holds copies of another size, or
               there is none yet: on to the other page. Never the one with the
               newest copy, which keeps it until a newer one is written, so a
               power cut at any point here still finds it. */
            if ((page->free == 0U) || (page->stored != (uint32_t)ee_state.size))
            {
                other = (uint8_t)(1U - ee_state.active);

                if (ee_holds_newest(other) != 0U)
                {
                    other = ee_state.active;
                }

                err  = ee_start_page(other);
                page = &ee_state.page[ee_state.active];
            }

            if (err == EE_ERR_NONE)
            {
                err = ee_put(page->free);

                /* The slot is used either way: one that read back wrong is
                   never written again. */
                page->free += ee_state.slot;

                if ((page->free + ee_state.slot) > (page->address + page->size))
                {
                    page->free = 0U;
                }
            }

            EE_LOCK();
        }

        ee_cache_on(cached);

        /* Give the flash back to other threads, error or not. */
        osal_mutex_unlock(&ee_state.mutex);
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Erase both pages, forgetting every copy.
 *
 * @return EE_ERR_NONE, EE_ERR_FLASH when the flash refused, EE_ERR_INVALID with no ee_init(), or
 *         EE_ERR_TIMEOUT or EE_ERR_MUTEX from the mutex.
 */
ee_err_t ee_format(void)
{
    ee_err_t   err    = EE_ERR_INVALID;
    osal_err_t lock   = OSAL_ERR_NONE;
    uint8_t    cached = 0U;
    uint8_t    index  = 0U;

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if (ee_state.size == 0U)
        {
            break;
        }

        /* One thread at a time. Without an RTOS osal takes nothing and this
           always succeeds. */
        lock = osal_mutex_lock(&ee_state.mutex, EE_TIMEOUT_MUTEX_MS);

        if (lock == OSAL_ERR_TIMEOUT)
        {
            /* Another thread kept the flash for the whole wait. */
            err = EE_ERR_TIMEOUT;
            break;
        }

        if (lock != OSAL_ERR_NONE)
        {
            /* Refused outright, such as from an interrupt. */
            err = EE_ERR_MUTEX;
            break;
        }

        err = EE_ERR_NONE;

        /* No break from here on: the mutex is held, and is given back below. */
        cached = ee_cache_off();
        EE_UNLOCK();
        EE_CLEAR_ERRORS();

        for (index = 0U; index < 2U; index++)
        {
            if (ee_erase(&ee_state.page[index]) == 0U)
            {
                err = EE_ERR_FLASH;
            }

            ee_state.page[index].stored = 0U;
            ee_state.page[index].free   = 0U;
        }

        EE_LOCK();
        ee_cache_on(cached);

        /* Nothing is kept, whatever the erase said, and the next copy starts
           a page again. */
        ee_state.seq    = 0U;
        ee_state.active = 1U;

        /* Give the flash back to other threads, error or not. */
        osal_mutex_unlock(&ee_state.mutex);
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief The most data ee_init() takes, in bytes.
 *
 * @return Bytes, or 0 when the flash has no two pages to use.
 */
size_t ee_capacity(void)
{
    ee_page_t page[2];
    size_t    capacity = ee_state.capacity;
    uint8_t   cached   = 0U;

    /* Once set up, what ee_init() found, so the cache is left alone while
       another thread may be writing. */
    if (ee_state.size == 0U)
    {
        cached   = ee_cache_off();
        capacity = (ee_locate(page) != 0U) ? (size_t)ee_capacity_of(page) : 0U;
        ee_cache_on(cached);
    }

    return capacity;
}

/*****************************************************************************************************/
/**
 * @brief End an NMI that a double ECC error raised while ee was reading its own pages.
 *
 * A power cut in the middle of a write can leave one unit of the flash half
 * written, and on most families with ECC the flash raises an NMI each time
 * such a unit is read. ee reads it when it looks for the newest copy, and
 * passes that copy over. Call this first in NMI_Handler, and return from the
 * handler when it says true. It takes only an error raised while ee itself
 * was reading, so any other NMI, an ECC error anywhere else among them, still
 * goes on to the rest of the handler. An H7 raises a bus fault instead, which
 * ee deals with by itself, and the F0 to F7, L0, L1 and C0 raise nothing: on
 * all of those it always says false.
 *
 * @return true when the NMI was ee's and is cleared: the handler should return.
 */
bool ee_nmi(void)
{
    bool taken = false;

#if defined(EE_ECC_NMI)
    if ((ee_state.reading != 0U) && EE_ECC_PENDING())
    {
        EE_ECC_ACK();
        ee_state.ecc = 1U;
        taken        = true;
    }
#endif

    return taken;
}

/*
 * ****************************************************************************************************
 * Private function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Switch the instruction cache off, on the families that have one in front of the flash.
 *
 * @return Whether it was on, for ee_cache_on().
 */
static uint8_t ee_cache_off(void)
{
    uint8_t cached = 0U;

#if defined(HAL_ICACHE_MODULE_ENABLED) && defined(ICACHE)
    /* Off while ee reads or changes its pages, and while the flash size is
       read: on an H5 or a U5 a cached read of it faults. */
    if (READ_BIT(ICACHE->CR, ICACHE_CR_EN) != 0U)
    {
        cached = 1U;
        (void)HAL_ICACHE_Disable();
    }
#endif

    return cached;
}

/*****************************************************************************************************/
/**
 * @brief Give the instruction cache back as ee_cache_off() found it.
 *
 * @param[in] cached  What ee_cache_off() returned.
 */
static void ee_cache_on(uint8_t cached)
{
#if defined(HAL_ICACHE_MODULE_ENABLED) && defined(ICACHE)
    /* Emptied as well, since the flash under it may have changed. */
    if (cached != 0U)
    {
        (void)HAL_ICACHE_Enable();
        (void)HAL_ICACHE_Invalidate();
    }
#else
    (void)cached;
#endif
}

/*****************************************************************************************************/
/**
 * @brief Start reading ee's pages, ready for a double ECC error from a unit a power cut left half written.
 *
 * @return What ee_guard_end() needs to put back.
 */
static uint32_t ee_guard_begin(void)
{
    uint32_t saved = 0U;

#if defined(EE_ECC_FAULT)
    /* Every interrupt held off, and a bus fault from a load ignored: an error
       then only sets the flash's flag, which ee_guard_end() reads. One left
       from before is not this read's, so it goes first. */
    saved = __get_FAULTMASK();
    EE_ECC_ACK();
    __set_FAULTMASK(1U);
    SCB->CCR |= SCB_CCR_BFHFNMIGN_Msk;
    __DSB();
    __ISB();
#elif defined(EE_ECC_NMI)
    /* A flag left from before is not this read's, so it goes first. From
       here on, an NMI the flash raises is ee's, and ee_nmi() takes it. */
    if (EE_ECC_PENDING())
    {
        EE_ECC_ACK();
    }

    ee_state.ecc     = 0U;
    ee_state.reading = 1U;
    __DSB();
#endif

    return saved;
}

/*****************************************************************************************************/
/**
 * @brief Finish reading ee's pages, and say whether every read was free of a double ECC error.
 *
 * @param[in] saved  What ee_guard_begin() returned.
 * @return 1 when nothing read had an error, 0 when something did and the data read is not to be used.
 */
static uint8_t ee_guard_end(uint32_t saved)
{
    uint8_t clean = 1U;

#if defined(EE_ECC_FAULT)
    __DSB();
    __ISB();
    clean = EE_ECC_PENDING() ? 0U : 1U;
    EE_ECC_ACK();
    SCB->CCR &= ~SCB_CCR_BFHFNMIGN_Msk;
    __DSB();
    __ISB();
    __set_FAULTMASK(saved);
#elif defined(EE_ECC_NMI)
    uint32_t wait = EE_ECC_WAIT;

    (void)saved;

    /* The NMI of the last read may not have been taken yet. It clears the
       flag, so ee waits for that, still marked as reading. A flag that
       raised no NMI at all is cleared here, and counts the same. */
    __DSB();
    __ISB();

    while (EE_ECC_PENDING() && (wait > 0U))
    {
        wait--;
    }

    if (EE_ECC_PENDING())
    {
        EE_ECC_ACK();
        ee_state.ecc = 1U;
    }

    ee_state.reading = 0U;
    clean            = (ee_state.ecc == 0U) ? 1U : 0U;
#else
    (void)saved;
#endif

    return clean;
}

/*****************************************************************************************************/
/**
 * @brief Where the second bank of the flash starts.
 *
 * Half way through the flash on most chips. But a smaller H7 or G47x starts it
 * where the biggest one does, with nothing between the two banks.
 *
 * @return Bytes from the start of the flash, or 0 when it is all one bank.
 */
static uint32_t ee_bank2(void)
{
    uint32_t bank2 = 0U;

#if defined(FLASH_OPTCR_nDBANK)
    /* An F76x or F77x, split or not by an option. */
    if (READ_BIT(FLASH->OPTCR, FLASH_OPTCR_nDBANK) == 0U)
    {
        bank2 = EE_FLASH_SIZE() / 2U;
    }
#elif defined(EE_SECTOR_MAP) && defined(FLASH_SECTOR_23)
    /* An F42x to F47x: always two banks at 2 MB, and by an option at 1 MB. */
    if ((EE_FLASH_SIZE() > 0x100000U) ||
        ((EE_FLASH_SIZE() == 0x100000U) && (READ_BIT(FLASH->OPTCR, FLASH_OPTCR_DB1M) != 0U)))
    {
        bank2 = EE_FLASH_SIZE() / 2U;
    }
#elif defined(EE_BANKS) && defined(FLASH_BANK_2) && defined(FLASH_BANK_SIZE)
    if ((!EE_WIDE_BANK()) && ((uint32_t)FLASH_BANK_SIZE < EE_FLASH_SIZE()))
    {
#if defined(STM32H7)
        bank2 = 0x100000U;
#elif defined(STM32G4)
        bank2 = 0x40000U;
#else
        bank2 = (uint32_t)FLASH_BANK_SIZE;
#endif
    }

#if defined(EE_SPLIT_OPTION)
    if ((READ_BIT(FLASH->OPTR, EE_SPLIT_OPTION) == 0U) && ((EE_FLASH_SIZE() / EE_PAGE_SIZE()) <= EE_PAGES_MAX))
    {
        bank2 = 0U;
    }
#endif
#endif

    return bank2;
}

/*****************************************************************************************************/
/**
 * @brief Find the two pages ee uses: the last two of the flash, or the two at EE_ADDRESS.
 *
 * @param[out] page  The two pages.
 * @return 1 when both lie inside the flash, 0 when they cannot be had.
 */
static uint8_t ee_locate(ee_page_t *page)
{
    uint8_t  found = 0U;
    uint32_t bank2 = ee_bank2();
    uint32_t half  = EE_FLASH_SIZE() / 2U;
    uint32_t end   = EE_FLASH_START + ((bank2 != 0U) ? (bank2 + half) : EE_FLASH_SIZE());

#if defined(FLASH_SFR_SFSA) && !defined(CORE_CM0PLUS)
    uint32_t secure = EE_FLASH_START + ((READ_BIT(FLASH->SFR, FLASH_SFR_SFSA) >> FLASH_SFR_SFSA_Pos) * EE_PAGE_SIZE());

    /* The top of a WB's flash belongs to its radio core, and on a WL5x it can:
       this core can neither erase nor write it. */
    if ((READ_BIT(FLASH->SFR, FLASH_SFR_FSD) == 0U) && (secure < end))
    {
        end = secure;
    }
#endif

    (void)memset(page, 0, 2U * sizeof(ee_page_t));

#if defined(EE_SECTOR_MAP)
    /* Sectors are not all one size, so each is found from an address in it:
       the last one and the one before it, or the one at EE_ADDRESS and the
       one after it. */
    if (EE_ADDRESS == 0U)
    {
        ee_sector(end - 1U, &page[1]);
        ee_sector(page[1].address - 1U, &page[0]);
    }
    else
    {
        ee_sector(EE_ADDRESS, &page[0]);
        ee_sector(page[0].address + page[0].size, &page[1]);
    }

    /* EE_ADDRESS has to be the start of a sector. */
    found = ((EE_ADDRESS == 0U) || (page[0].address == (uint32_t)EE_ADDRESS)) ? 1U : 0U;
#else
    page[0].size    = EE_PAGE_SIZE();
    page[1].size    = page[0].size;
    page[0].address = (EE_ADDRESS != 0U) ? (uint32_t)EE_ADDRESS : (end - (2U * page[0].size));
    page[1].address = page[0].address + page[0].size;

    ee_number(&page[0]);
    ee_number(&page[1]);

    /* EE_ADDRESS has to be the start of a page. */
    found = (((page[0].address - EE_FLASH_START) % page[0].size) == 0U) ? 1U : 0U;
#endif

    /* Side by side and both inside the flash, so a chip with fewer than two
       pages, or an EE_ADDRESS outside it, is refused. So is the very first
       page, which holds the vector table: a chip with only two would lose its
       program. */
    if ((end <= EE_FLASH_START) || (page[0].address <= EE_FLASH_START) ||
        ((page[0].address + page[0].size) != page[1].address) || (page[1].address >= end) ||
        (page[1].size > (end - page[1].address)))
    {
        found = 0U;
    }

    /* Nor may either lie between the banks, where a smaller part has nothing. */
    if ((bank2 > half) && (page[0].address < (EE_FLASH_START + bank2)) &&
        ((page[1].address + page[1].size) > (EE_FLASH_START + half)))
    {
        found = 0U;
    }

    return found;
}

#if defined(EE_SECTOR_MAP)
/*****************************************************************************************************/
/**
 * @brief The sector an address is in, on an F2, F4 or F7.
 *
 * @param[in]  address  An address inside the flash.
 * @param[out] page     Its start, size and number.
 */
static void ee_sector(uint32_t address, ee_page_t *page)
{
    uint32_t offset = address - EE_FLASH_START;
    uint32_t base   = EE_FLASH_START;
    uint32_t first  = 0U;
    uint32_t bank2  = ee_bank2();
    bool     second = (bank2 != 0U) && (offset >= bank2);

    /* With two banks each has the same sectors, and those of bank 2 count from
       12, wherever it is in the memory map. */
    if ((bank2 != 0U) && (second != EE_SWAPPED()))
    {
        first = 12U;
    }

    if (second)
    {
        offset -= bank2;
        base   += bank2;
    }

    /* Four small sectors, one of four times that, then eight times that from
       there on: 16, 64 and 128 KB, or 32, 128 and 256 KB. */
    if (offset < (4U * EE_SECTOR_UNIT))
    {
        page->number  = offset / EE_SECTOR_UNIT;
        page->size    = EE_SECTOR_UNIT;
        page->address = base + (page->number * EE_SECTOR_UNIT);
    }
    else if (offset < (8U * EE_SECTOR_UNIT))
    {
        page->number  = 4U;
        page->size    = 4U * EE_SECTOR_UNIT;
        page->address = base + (4U * EE_SECTOR_UNIT);
    }
    else
    {
        page->number  = 5U + ((offset - (8U * EE_SECTOR_UNIT)) / (8U * EE_SECTOR_UNIT));
        page->size    = 8U * EE_SECTOR_UNIT;
        page->address = base + (8U * EE_SECTOR_UNIT) + ((page->number - 5U) * 8U * EE_SECTOR_UNIT);
    }

    page->number += first;
}
#else
/*****************************************************************************************************/
/**
 * @brief The page or sector number of a page, and its bank, for an erase.
 *
 * @param[in,out] page  Its address and size are read, its number and bank filled in.
 */
static void ee_number(ee_page_t *page)
{
    uint32_t offset = page->address - EE_FLASH_START;
    uint32_t bank2  = ee_bank2();
    bool     second = (bank2 != 0U) && (offset >= bank2);

    /* Two banks, each numbered from 0. */
    page->number = (second ? (offset - bank2) : offset) / page->size;

#if defined(EE_BANKS)
    page->bank = FLASH_BANK_1;

#if defined(FLASH_BANK_2)
    if ((bank2 != 0U) && (second != EE_SWAPPED()))
    {
        page->bank = FLASH_BANK_2;
    }
#endif
#endif
}
#endif

/*****************************************************************************************************/
/**
 * @brief The most data one copy can hold in the smaller of the two pages.
 *
 * @param[in] page  The two pages.
 * @return Bytes, 0 when a page cannot hold its header and one copy.
 */
static uint32_t ee_capacity_of(const ee_page_t *page)
{
    uint32_t smaller  = (page[0].size < page[1].size) ? page[0].size : page[1].size;
    uint32_t capacity = 0U;

    /* A page starts with its header, one unit, and a copy starts with its
       sequence number and CRC. */
    if (smaller > (EE_UNIT + EE_SLOT_HEAD))
    {
        capacity = smaller - EE_UNIT - EE_SLOT_HEAD;
    }

    return (capacity > EE_SIZE_MAX) ? EE_SIZE_MAX : capacity;
}

/*****************************************************************************************************/
/**
 * @brief Bytes one copy takes: its head and the data, rounded up to whole units.
 *
 * @param[in] size  Bytes of data.
 * @return Bytes of flash.
 */
static uint32_t ee_slot_size(uint32_t size)
{
    return ((EE_SLOT_HEAD + size + EE_UNIT - 1U) / EE_UNIT) * EE_UNIT;
}

/*****************************************************************************************************/
/**
 * @brief Read both pages, to find the newest copy and where the next one goes.
 */
static void ee_scan(void)
{
    ee_state.seq         = 0U;
    ee_state.newest      = 0U;
    ee_state.newest_size = 0U;

    ee_scan_page(0U);
    ee_scan_page(1U);

    /* The next copy goes beside the newest. With none, the first one starts
       page 0, unless page 1 is already started for it. */
    if (ee_state.seq != 0U)
    {
        ee_state.active = ee_holds_newest(1U);
    }
    else
    {
        ee_state.active = 1U;
    }
}

/*****************************************************************************************************/
/**
 * @brief Read one page: its header, then each copy until the first unwritten one.
 *
 * @param[in] index  Which page, 0 or 1.
 */
static void ee_scan_page(uint8_t index)
{
    ee_page_t *page    = &ee_state.page[index];
    uint32_t   end     = page->address + page->size;
    uint32_t   saved   = 0U;
    uint32_t   magic   = 0U;
    uint32_t   head    = 0U;
    uint32_t   stored  = 0U;
    uint32_t   slot    = 0U;
    uint32_t   address = 0U;
    uint32_t   seq     = 0U;
    uint8_t    clean   = 0U;
    uint8_t    erased  = 0U;
    uint8_t    valid   = 0U;

    page->stored = 0U;
    page->free   = 0U;

    saved  = ee_guard_begin();
    magic  = ee_word(page->address);
    head   = ee_word(page->address + 4U);
    clean  = ee_guard_end(saved);
    stored = head & 0xFFFFU;

    /* A page ee started: its magic, and the data size with its complement, so
       a header cut short by a power cut is not believed. */
    if ((clean != 0U) && (magic == EE_MAGIC) && ((head >> 16U) == (stored ^ 0xFFFFU)) && (stored != 0U))
    {
        page->stored = stored;
        slot         = ee_slot_size(stored);

        /* Copies are written in order, so the first unwritten one is where
           the next goes. A copy that fails its CRC, or has a unit that does
           not read, was cut short, and is passed over and never written
           again. */
        for (address = page->address + EE_UNIT; (address + slot) <= end; address += slot)
        {
            saved  = ee_guard_begin();
            erased = ee_erased(address, slot);
            seq    = ee_word(address);
            valid  = ((erased == 0U) && (seq != EE_ERASED_WORD) && (seq > ee_state.seq) &&
                      (ee_word(address + 4U) == ee_crc(seq, EE_FLASH_AT(address + EE_SLOT_HEAD, stored), stored)))
                         ? 1U
                         : 0U;
            clean  = ee_guard_end(saved);

            if ((clean != 0U) && (erased != 0U))
            {
                page->free = address;
                break;
            }

            if ((clean != 0U) && (valid != 0U))
            {
                ee_state.seq         = seq;
                ee_state.newest      = address;
                ee_state.newest_size = stored;
            }
        }
    }
}

/*****************************************************************************************************/
/**
 * @brief The CRC-32 of a copy: its sequence number, then its data.
 *
 * @param[in] seq   Its sequence number.
 * @param[in] data  Its data.
 * @param[in] size  Bytes of data.
 * @return The CRC-32, as Ethernet and zip compute it.
 */
static uint32_t ee_crc(uint32_t seq, const uint8_t *data, uint32_t size)
{
    /* Half a byte at a time, with a table of 16 words rather than 256. */
    static const uint32_t table[16] =
    {
        0x00000000U, 0x1DB71064U, 0x3B6E20C8U, 0x26D930ACU, 0x76DC4190U, 0x6B6B51F4U,
        0x4DB26158U, 0x5005713CU, 0xEDB88320U, 0xF00F9344U, 0xD6D6A3E8U, 0xCB61B38CU,
        0x9B64C2B0U, 0x86D3D2D4U, 0xA00AE278U, 0xBDBDF21CU,
    };
    uint32_t crc  = 0xFFFFFFFFU;
    uint32_t i    = 0U;
    uint8_t  byte = 0U;

    for (i = 0U; i < (4U + size); i++)
    {
        /* The sequence number first, lowest byte first, as it lies in flash. */
        byte = (i < 4U) ? (uint8_t)(seq >> (8U * i)) : data[i - 4U];
        crc  = (crc >> 4U) ^ table[(crc ^ byte) & 0x0FU];
        crc  = (crc >> 4U) ^ table[(crc ^ ((uint32_t)byte >> 4U)) & 0x0FU];
    }

    return crc ^ 0xFFFFFFFFU;
}

/*****************************************************************************************************/
/**
 * @brief Whether the flash from an address on is all erased.
 *
 * @param[in] address  Where to start.
 * @param[in] size     Bytes to look at.
 * @return 1 when every byte is erased.
 */
static uint8_t ee_erased(uint32_t address, uint32_t size)
{
    const uint8_t *flash  = EE_FLASH_AT(address, size);
    uint8_t        erased = 1U;
    uint32_t       i      = 0U;

    for (i = 0U; (i < size) && (erased != 0U); i++)
    {
        erased = (flash[i] == EE_ERASED) ? 1U : 0U;
    }

    return erased;
}

/*****************************************************************************************************/
/**
 * @brief Read a 32 bit word from the flash, lowest byte first.
 *
 * @param[in] address  Where it is.
 * @return The word.
 */
static uint32_t ee_word(uint32_t address)
{
    uint32_t word = 0U;

    (void)memcpy(&word, EE_FLASH_AT(address, sizeof(word)), sizeof(word));

    return word;
}

/*****************************************************************************************************/
/**
 * @brief Whether a page holds the newest copy.
 *
 * @param[in] index  Which page, 0 or 1.
 * @return 1 when it does, 0 when it does not or there is none.
 */
static uint8_t ee_holds_newest(uint8_t index)
{
    const ee_page_t *page = &ee_state.page[index];

    return ((ee_state.seq != 0U) && (ee_state.newest >= page->address) &&
            (ee_state.newest < (page->address + page->size))) ? 1U : 0U;
}

/*****************************************************************************************************/
/**
 * @brief Erase a page and start it: its header, with the size of the data it holds.
 *
 * @param[in] index  Which page, 0 or 1.
 * @return EE_ERR_NONE, with the page now the one in use, or EE_ERR_FLASH.
 */
static ee_err_t ee_start_page(uint8_t index)
{
    ee_err_t   err   = EE_ERR_FLASH;
    ee_page_t *page  = &ee_state.page[index];
    uint32_t   saved = 0U;
    uint8_t    same  = 0U;
    uint32_t   unit[EE_UNIT / 4U];

    /* Forgotten first: should this fail half way, the page is started again
       next time. */
    page->stored = 0U;
    page->free   = 0U;

    (void)memset(unit, EE_ERASED, sizeof(unit));
    unit[0] = EE_MAGIC;
    unit[1] = (uint32_t)ee_state.size | (((uint32_t)ee_state.size ^ 0xFFFFU) << 16U);

    if ((ee_erase(page) != 0U) && (ee_program(page->address, (const uint8_t *)unit) != 0U))
    {
        saved = ee_guard_begin();
        same  = (memcmp(EE_FLASH_AT(page->address, sizeof(unit)), unit, sizeof(unit)) == 0) ? 1U : 0U;

        if ((ee_guard_end(saved) != 0U) && (same != 0U))
        {
            page->stored    = (uint32_t)ee_state.size;
            page->free      = page->address + EE_UNIT;
            ee_state.active = index;
            err             = EE_ERR_NONE;
        }
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Write the data as the newest copy, at an unwritten slot, and check it reads back.
 *
 * @param[in] address  The slot.
 * @return EE_ERR_NONE, or EE_ERR_FLASH when the flash refused or read back wrong.
 */
static ee_err_t ee_put(uint32_t address)
{
    ee_err_t err    = EE_ERR_NONE;
    uint32_t seq    = ee_state.seq + 1U;
    uint32_t crc    = ee_crc(seq, ee_state.data, (uint32_t)ee_state.size);
    uint32_t offset = 0U;
    uint32_t at     = 0U;
    uint32_t i      = 0U;
    uint32_t saved  = 0U;
    uint8_t  same   = 0U;
    uint8_t *bytes  = NULL;
    uint32_t unit[EE_UNIT / 4U];

    /* Unit by unit, the sequence number and CRC first. Should the power go
       part way, the copy fails its CRC and the one before it is still the
       newest. */
    for (offset = 0U; (err == EE_ERR_NONE) && (offset < ee_state.slot); offset += EE_UNIT)
    {
        bytes = (uint8_t *)unit;

        for (i = 0U; i < EE_UNIT; i++)
        {
            at = offset + i;

            if (at < 4U)
            {
                bytes[i] = (uint8_t)(seq >> (8U * at));
            }
            else if (at < EE_SLOT_HEAD)
            {
                bytes[i] = (uint8_t)(crc >> (8U * (at - 4U)));
            }
            else if ((at - EE_SLOT_HEAD) < (uint32_t)ee_state.size)
            {
                bytes[i] = ee_state.data[at - EE_SLOT_HEAD];
            }
            else
            {
                bytes[i] = EE_ERASED;
            }
        }

        if (ee_program(address + offset, bytes) == 0U)
        {
            err = EE_ERR_FLASH;
        }
    }

    /* Read back, as the next ee_init() will. */
    if (err == EE_ERR_NONE)
    {
        saved = ee_guard_begin();
        same  = ((ee_word(address) == seq) && (ee_word(address + 4U) == crc) &&
                 (memcmp(EE_FLASH_AT(address + EE_SLOT_HEAD, ee_state.size), ee_state.data, ee_state.size) == 0))
                    ? 1U
                    : 0U;

        if ((ee_guard_end(saved) == 0U) || (same == 0U))
        {
            err = EE_ERR_FLASH;
        }
    }

    if (err == EE_ERR_NONE)
    {
        ee_state.seq         = seq;
        ee_state.newest      = address;
        ee_state.newest_size = (uint32_t)ee_state.size;
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Program one unit, in as many steps as the family takes.
 *
 * @param[in] address  Where, on a unit boundary.
 * @param[in] unit     EE_UNIT bytes, 4 byte aligned.
 * @return 1 when every step was taken.
 */
static uint8_t ee_program(uint32_t address, const uint8_t *unit)
{
    uint8_t  done   = 1U;
    uint32_t offset = 0U;
#if defined(EE_DATA_32)
    uint32_t value  = 0U;
#elif !defined(EE_DATA_BY_ADDRESS)
    uint64_t value  = 0U;
#endif

    for (offset = 0U; (done != 0U) && (offset < EE_UNIT); offset += EE_STEP)
    {
#if defined(EE_DATA_BY_ADDRESS)
        done = (HAL_FLASH_Program(EE_PROGRAM_TYPE, address + offset, EE_DATA_ADDRESS(&unit[offset])) == HAL_OK)
                   ? 1U
                   : 0U;
#else
        /* One step, into the low bytes: on an F2, F4 or F7 a uint64_t carries
           a word. */
        value = 0U;
        (void)memcpy(&value, &unit[offset], EE_STEP);
        done  = (HAL_FLASH_Program(EE_PROGRAM_TYPE, address + offset, value) == HAL_OK) ? 1U : 0U;
#endif
    }

    ee_drop_dcache(address, EE_UNIT);

    return done;
}

/*****************************************************************************************************/
/**
 * @brief Erase one page, and check it reads back erased.
 *
 * @param[in] page  The page.
 * @return 1 when it is erased.
 */
static uint8_t ee_erase(const ee_page_t *page)
{
    FLASH_EraseInitTypeDef erase;
    uint32_t               error = 0U;
    uint32_t               saved = 0U;
    uint8_t                done  = 0U;

    (void)memset(&erase, 0, sizeof(erase));

#if defined(EE_ERASE_BY_ADDRESS)
    erase.TypeErase   = FLASH_TYPEERASE_PAGES;
    erase.PageAddress = page->address;
    erase.NbPages     = 1U;
#elif defined(EE_ERASE_BY_PAGE)
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Page      = page->number;
    erase.NbPages   = 1U;
#else
    erase.TypeErase = FLASH_TYPEERASE_SECTORS;
    erase.Sector    = page->number;
    erase.NbSectors = 1U;
#endif
#if defined(EE_BANKS)
    erase.Banks = page->bank;
#endif
#if defined(EE_VOLTAGE_RANGE)
    erase.VoltageRange = EE_VOLTAGE_RANGE;
#endif

    if (HAL_FLASHEx_Erase(&erase, &error) == HAL_OK)
    {
        ee_drop_dcache(page->address, page->size);

        saved = ee_guard_begin();
        done  = ee_erased(page->address, page->size);

        if (ee_guard_end(saved) == 0U)
        {
            done = 0U;
        }
    }

    return done;
}

/*****************************************************************************************************/
/**
 * @brief Drop what the data cache of an F7 or H7 holds of the flash, so reads see it as it is now.
 *
 * @param[in] address  Where to start.
 * @param[in] size     Bytes.
 */
static void ee_drop_dcache(uint32_t address, uint32_t size)
{
#if defined(__DCACHE_PRESENT) && (__DCACHE_PRESENT == 1U)
    if ((SCB->CCR & SCB_CCR_DC_Msk) != 0U)
    {
        SCB_InvalidateDCache_by_Addr((void *)(uintptr_t)address, (int32_t)size);
    }
#else
    (void)address;
    (void)size;
#endif
}
