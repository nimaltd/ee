/**
 * @file        main.h
 * @brief       Host stub standing in for the CubeMX generated main.h and the flash HAL.
 * @version     5.0.0
 *
 * @author      Nima Askari (NimaLTD)
 * @website     https://nimaltd.com
 * @email       nima.askari@gmail.com
 * @github      https://www.github.com/nimaltd
 *
 * @copyright   (c) 2026 Nima Askari (NimaLTD)
 *              SPDX-License-Identifier: Apache-2.0
 *              See LICENSE.md in the project root for the full license text.
 *
 * @note        This file exists only so the library can be compiled and tested
 *              on a PC. It is not part of the shipped library, and it is never
 *              on the include path of a real STM32 build. It stands in for one
 *              of five families, chosen by the build, each spelled the way its
 *              own HAL spells it, so every way ee erases and programs is run:
 *              TEST_FAMILY_G4  double words, pages by number, two banks or one,
 *                              an NMI for an ECC error, flagged in ECCR
 *              TEST_FAMILY_H5  quad words by address, sectors, two banks, an
 *                              NMI for an ECC error, flagged in ECCDETR
 *              TEST_FAMILY_F4  words, sectors of three sizes, a 2 MB F429
 *              TEST_FAMILY_L0  words as uint32_t, pages by address, erased to 0
 *              TEST_FAMILY_H7  256 bit flash words, 128 KB sectors, two banks,
 *                              a bus fault for an ECC error
 *              The HAL functions here are implemented by the tests, over a
 *              model of the flash.
 */

#ifndef MAIN_H
#define MAIN_H

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdint.h>

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

/* CMSIS spells volatile this way. */
#define __IO                            volatile

/* As the HAL defines it with USE_FULL_ASSERT set, so the tests see a NULL
   argument stopped. The tests define assert_failed(). */
#define assert_param(expr)              ((expr) ? (void)0U : assert_failed((uint8_t *)__FILE__, __LINE__))

#define HAL_MAX_DELAY                   0xFFFFFFFFU

#define READ_BIT(REG, BIT)              ((REG) & (BIT))

/* The model knows which registers clear a flag when 1 is written to it. */
#define SET_BIT(REG, BIT)               test_set_bit(&(REG), (uint32_t)(BIT))

/* Barriers do nothing on a PC, where an NMI the model raises is taken at
   once. */
#define __DSB()                         ((void)0)
#define __ISB()                         ((void)0)

#define FLASH_BASE                      0x08000000U

/* The registers ee touches, in a model the tests own. */
#define FLASH                           (&test_flash_regs)

/* ee reads the flash through these. The tests map an STM32 address into
   their model of it, and a pointer on a 64 bit PC into an address the HAL can
   take as a uint32_t. */
#define EE_FLASH_AT(address, size)      test_flash_at((address), (size))
#define EE_DATA_ADDRESS(data)           test_data_address(data)

#if defined(TEST_FAMILY_G4)

#define STM32G4
#define STM32G474xx

#define FLASH_TYPEPROGRAM_DOUBLEWORD    0x00000001U
#define FLASH_TYPEPROGRAM_FAST          0x00040000U
#define FLASH_TYPEERASE_PAGES           0x00U
#define FLASH_TYPEERASE_MASSERASE       0x01U
#define FLASH_BANK_1                    0x00000001U
#define FLASH_BANK_2                    0x00000002U
#define FLASH_OPTR_DBANK                0x00400000U

/* The flash size register, as the G4 HAL reads it, from the tests' model. */
#define FLASH_SIZE                      (test_flash_size)
#define FLASH_BANK_SIZE                 (FLASH_SIZE >> 1)
#define FLASH_PAGE_SIZE                 0x800U
#define FLASH_PAGE_SIZE_128_BITS        0x1000U

#define FLASH_FLAG_ALL_ERRORS           0x0000C3FAU
#define __HAL_FLASH_CLEAR_FLAG(flags)   (test_flash_regs.SR &= ~(uint32_t)(flags))

/* A double ECC error in the lower or upper half of a 128 bit read. */
#define FLASH_ECCR_ECCD                 0x80000000U
#define FLASH_ECCR_ECCD2                0x20000000U

#elif defined(TEST_FAMILY_H5)

#define STM32H5
#define STM32H503xx

#define FLASH_TYPEPROGRAM_QUADWORD      0x00000002U
#define FLASH_TYPEPROGRAM_HALFWORD_EDATA 0x00010002U
#define FLASH_TYPEERASE_SECTORS         0x00000004U
#define FLASH_TYPEERASE_MASSERASE       0x00008000U
#define FLASH_BANK_1                    0x00000001U
#define FLASH_BANK_2                    0x00000002U

#define FLASH_SIZE                      (test_flash_size)
#define FLASH_BANK_SIZE                 (FLASH_SIZE >> 1U)
#define FLASH_SECTOR_SIZE               0x2000U

/* The two banks have changed places in the memory map. */
#define FLASH_OPTSR_SWAP_BANK           0x80000000U

#define FLASH_FLAG_ALL_ERRORS           0x00FE0000U
#define __HAL_FLASH_CLEAR_FLAG(flags)   (test_flash_regs.SR &= ~(uint32_t)(flags))

/* A double ECC error, in FLASH_ECCDETR. */
#define FLASH_ECCR_ECCD                 0x80000000U

#elif defined(TEST_FAMILY_F4)

#define STM32F4
#define STM32F429xx

/* The supply in mV, as CubeMX writes it in the HAL's configuration. */
#ifndef VDD_VALUE
#define VDD_VALUE                       3300U
#endif

#define FLASH_TYPEPROGRAM_BYTE          0x00000000U
#define FLASH_TYPEPROGRAM_HALFWORD      0x00000001U
#define FLASH_TYPEPROGRAM_WORD          0x00000002U
#define FLASH_TYPEPROGRAM_DOUBLEWORD    0x00000003U
#define FLASH_TYPEERASE_SECTORS         0x00000000U
#define FLASH_TYPEERASE_MASSERASE       0x00000001U
#define FLASH_VOLTAGE_RANGE_1           0x00000000U
#define FLASH_VOLTAGE_RANGE_2           0x00000001U
#define FLASH_VOLTAGE_RANGE_3           0x00000002U
#define FLASH_BANK_1                    1U
#define FLASH_BANK_2                    2U
#define FLASH_SECTOR_23                 23U

/* Two banks on a 1 MB part, and the two changed places in the memory map. */
#define FLASH_OPTCR_DB1M                0x40000000U
#define SYSCFG                          (&test_syscfg)
#define SYSCFG_MEMRMP_UFB_MODE          0x00000100U

/* No FLASH_SIZE macro on an F4: ee reads the register, here the tests'. */
#define FLASHSIZE_BASE                  ((uintptr_t)&test_flash_size_kb)

#define FLASH_FLAG_OPERR                0x00000002U
#define FLASH_FLAG_WRPERR               0x00000010U
#define FLASH_FLAG_PGAERR               0x00000020U
#define FLASH_FLAG_PGPERR               0x00000040U
#define FLASH_FLAG_PGSERR               0x00000080U
#define __HAL_FLASH_CLEAR_FLAG(flags)   (test_flash_regs.SR &= ~(uint32_t)(flags))

#elif defined(TEST_FAMILY_L0)

#define STM32L0
#define STM32L053xx

#define FLASH_TYPEPROGRAM_WORD          0x02U
#define FLASH_TYPEERASE_PAGES           0x00U

#define FLASH_SIZE                      (test_flash_size)
#define FLASH_PAGE_SIZE                 128U

#elif defined(TEST_FAMILY_H7)

#define STM32H7
#define STM32H743xx

#define FLASH_TYPEPROGRAM_FLASHWORD     0x01U
#define FLASH_TYPEERASE_SECTORS         0x00U
#define FLASH_TYPEERASE_MASSERASE       0x01U
#define FLASH_VOLTAGE_RANGE_1           0x00000000U
#define FLASH_VOLTAGE_RANGE_3           0x00000020U
#define FLASH_CR_PSIZE                  0x00000030U
#define FLASH_BANK_1                    0x01U
#define FLASH_BANK_2                    0x02U
#define FLASH_NB_32BITWORD_IN_FLASHWORD 8U

#define FLASH_SIZE                      (test_flash_size)
#define FLASH_BANK_SIZE                 (FLASH_SIZE >> 1)
#define FLASH_SECTOR_SIZE               0x00020000UL

/* Bit 31 says bank 2, as in the H7 HAL. */
#define FLASH_FLAG_ALL_ERRORS_BANK1     0x07EE0000U
#define FLASH_FLAG_ALL_ERRORS_BANK2     0x87EE0000U
#define __HAL_FLASH_CLEAR_FLAG(flags)   ((((flags) & 0x80000000U) != 0U)                                     \
                                         ? (test_flash_regs.SR2 &= ~((uint32_t)(flags) & 0x7FFFFFFFU))        \
                                         : (test_flash_regs.SR &= ~(uint32_t)(flags)))
#define __HAL_FLASH_GET_FLAG(flag)      ((((flag) & 0x80000000U) != 0U)                                      \
                                         ? ((test_flash_regs.SR2 & ((flag) & 0x7FFFFFFFU)) == ((flag) & 0x7FFFFFFFU)) \
                                         : ((test_flash_regs.SR & (flag)) == (flag)))

/* A double ECC error, which on an H7 is a bus fault, and what lets ee read
   through one: FAULTMASK, and BFHFNMIGN in the core's CCR. */
#define DUAL_BANK
#define FLASH_FLAG_DBECCERR_BANK1       0x04000000U
#define FLASH_FLAG_DBECCERR_BANK2       0x84000000U
#define SCB                             (&test_scb)
#define SCB_CCR_BFHFNMIGN_Msk           0x00000100U

#else
#error "Build the tests with one TEST_FAMILY_ defined"
#endif

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief HAL status, with the HAL's own values.
 */
typedef enum
{
    HAL_OK      = 0x00U,
    HAL_ERROR   = 0x01U,
    HAL_BUSY    = 0x02U,
    HAL_TIMEOUT = 0x03U,

} HAL_StatusTypeDef;

/*****************************************************************************************************/
/**
 * @brief The flash registers ee reads or clears.
 */
typedef struct
{
    __IO uint32_t OPTR;    /**< Option bits, DBANK among them on a G4.  */
    __IO uint32_t OPTCR;   /**< Option bits of an F4, DB1M among them.  */
    __IO uint32_t OPTSR_CUR; /**< Option bits of an H5, the swap too.   */
    __IO uint32_t SR;      /**< Error flags, of bank 1 on an H7.        */
    __IO uint32_t SR2;     /**< Error flags of bank 2 on an H7.         */
    __IO uint32_t ECCR;    /**< ECC flags of a G4, cleared by a 1.      */
    __IO uint32_t ECCDETR; /**< ECC flags of an H5, cleared by a 1.     */

} FLASH_TypeDef;

/*****************************************************************************************************/
/**
 * @brief The part of an F4's SYSCFG ee reads.
 */
typedef struct
{
    __IO uint32_t MEMRMP; /**< Which bank comes first. */

} SYSCFG_TypeDef;

/*****************************************************************************************************/
/**
 * @brief The part of the core's System Control Block ee touches on an H7.
 */
typedef struct
{
    __IO uint32_t CCR; /**< Configuration and control. */

} SCB_Type;

/*****************************************************************************************************/
/**
 * @brief What an erase is given, with the fields this family's HAL has, in its order.
 */
typedef struct
{
#if defined(TEST_FAMILY_G4)
    uint32_t TypeErase;
    uint32_t Banks;
    uint32_t Page;
    uint32_t NbPages;
#elif defined(TEST_FAMILY_H5)
    uint32_t TypeErase;
    uint32_t Banks;
    uint32_t Sector;
    uint32_t NbSectors;
#elif defined(TEST_FAMILY_F4) || defined(TEST_FAMILY_H7)
    uint32_t TypeErase;
    uint32_t Banks;
    uint32_t Sector;
    uint32_t NbSectors;
    uint32_t VoltageRange;
#else
    uint32_t TypeErase;
    uint32_t PageAddress;
    uint32_t NbPages;
#endif

} FLASH_EraseInitTypeDef;

/*
 * ****************************************************************************************************
 * Global variables
 * ****************************************************************************************************
*/

extern FLASH_TypeDef test_flash_regs;
extern SCB_Type      test_scb;
extern SYSCFG_TypeDef test_syscfg;
extern uint32_t      test_flash_size;
extern uint16_t      test_flash_size_kb;

/* EE_ADDRESS, in the builds that let the tests move it. */
#if defined(TEST_ADDRESS)
extern uint32_t      test_ee_address;
#endif

/*
 * ****************************************************************************************************
 * Public function prototypes
 * ****************************************************************************************************
*/

void              assert_failed(uint8_t *file, uint32_t line);
const uint8_t    *test_flash_at(uint32_t address, uint32_t size);
uint32_t          test_data_address(const void *data);
void              test_set_bit(__IO uint32_t *reg, uint32_t bits);
uint32_t          __get_FAULTMASK(void);
void              __set_FAULTMASK(uint32_t faultmask);

HAL_StatusTypeDef HAL_FLASH_Unlock(void);
HAL_StatusTypeDef HAL_FLASH_Lock(void);
HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef *pEraseInit, uint32_t *PageError);

#if defined(TEST_FAMILY_H5) || defined(TEST_FAMILY_H7)
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t TypeProgram, uint32_t FlashAddress, uint32_t DataAddress);
#elif defined(TEST_FAMILY_L0)
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t TypeProgram, uint32_t Address, uint32_t Data);
#else
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t TypeProgram, uint32_t Address, uint64_t Data);
#endif

#endif /* MAIN_H */
