/**
 * @file    osal.h
 * @brief   OS Abstraction Layer — M0 雛形（bare-metal stub）
 *
 * 設計意圖：
 *  - 目前 (M0~M8) 為 bare-metal，所有 API 以 no-op / 直接 HAL 包裝實作。
 *  - M8.5 移植 FreeRTOS 時，只需替換本層實作，上層 service/app 不變。
 *  - 未來 (vision 階段) 也直接複用同一套抽象。
 *
 * 命名規則：
 *  - 型別：osal_xxx_t
 *  - 函式：osal_xxx_yyy()
 *  - 巨集：OSAL_XXX
 */
#ifndef CORE_SERVICE_OSAL_OSAL_H_
#define CORE_SERVICE_OSAL_OSAL_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ===== 狀態碼 ===== */
typedef enum {
    OSAL_OK            = 0,
    OSAL_ERR           = -1,
    OSAL_ERR_TIMEOUT   = -2,
    OSAL_ERR_NOMEM     = -3,
    OSAL_ERR_PARAM     = -4,
    OSAL_ERR_UNSUPPORT = -5,
} osal_status_t;

/* 等待時間特殊值 */
#define OSAL_WAIT_FOREVER  0xFFFFFFFFu
#define OSAL_NO_WAIT       0u

/* ===== 抽象 handle（bare-metal 階段為 dummy） ===== */
typedef void* osal_task_t;
typedef void* osal_mutex_t;
typedef void* osal_sem_t;
typedef void* osal_queue_t;

/* ===== 系統 ===== */
osal_status_t osal_init(void);
uint32_t      osal_get_tick_ms(void);
void          osal_delay_ms(uint32_t ms);

/* ===== 臨界區（bare-metal: 關/開全域中斷） ===== */
void osal_enter_critical(void);
void osal_exit_critical(void);

/* ===== Task（bare-metal: 不真的建立 thread；M8.5 才實作） ===== */
typedef void (*osal_task_fn_t)(void* arg);

osal_status_t osal_task_create(osal_task_t* out_task,
                               const char*  name,
                               osal_task_fn_t fn,
                               void*        arg,
                               uint32_t     stack_words,
                               uint32_t     priority);

/* ===== Mutex（bare-metal: no-op） ===== */
osal_status_t osal_mutex_create(osal_mutex_t* out_mtx);
osal_status_t osal_mutex_lock  (osal_mutex_t  mtx, uint32_t timeout_ms);
osal_status_t osal_mutex_unlock(osal_mutex_t  mtx);
osal_status_t osal_mutex_delete(osal_mutex_t  mtx);

/* ===== Semaphore（bare-metal: 以 volatile 計數模擬） ===== */
osal_status_t osal_sem_create (osal_sem_t* out_sem, uint32_t max, uint32_t init);
osal_status_t osal_sem_take   (osal_sem_t  sem, uint32_t timeout_ms);
osal_status_t osal_sem_give   (osal_sem_t  sem);
osal_status_t osal_sem_give_isr(osal_sem_t sem);
osal_status_t osal_sem_delete (osal_sem_t  sem);

/* ===== Queue（M3 才會用；M0 先留 prototype） ===== */
osal_status_t osal_queue_create(osal_queue_t* out_q, size_t item_size, size_t depth);
osal_status_t osal_queue_send  (osal_queue_t q, const void* item, uint32_t timeout_ms);
osal_status_t osal_queue_send_isr(osal_queue_t q, const void* item);
osal_status_t osal_queue_recv  (osal_queue_t q, void* out_item, uint32_t timeout_ms);
osal_status_t osal_queue_delete(osal_queue_t q);

#ifdef __cplusplus
}
#endif

#endif /* CORE_SERVICE_OSAL_OSAL_H_ */
