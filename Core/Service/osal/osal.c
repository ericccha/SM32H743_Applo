/**
 * @file    osal.c
 * @brief   OSAL bare-metal 實作（M0 階段）
 *
 * - tick / delay 直接用 HAL_GetTick / HAL_Delay
 * - 臨界區 = 關/開全域中斷
 * - mutex / sem / queue 暫以最小可用形式或 stub 實作
 *   （未真正排程，bare-metal 主迴圈下足以驗證 API 串接）
 *
 * 重要：M8.5 將整個檔案改為 FreeRTOS 版本，header 不變。
 */
#include "osal.h"
#include "stm32h7xx_hal.h"

#include <string.h>

/* =========================================================
 * 系統 / 時間
 * ========================================================= */
osal_status_t osal_init(void)
{
    /* bare-metal：HAL 已在 main 初始化，這裡無事可做 */
    return OSAL_OK;
}

uint32_t osal_get_tick_ms(void)
{
    return HAL_GetTick();
}

void osal_delay_ms(uint32_t ms)
{
    HAL_Delay(ms);
}

/* =========================================================
 * 臨界區（巢狀計數）
 * ========================================================= */
static volatile uint32_t s_crit_nest = 0;
static uint32_t          s_crit_primask = 0;

void osal_enter_critical(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (s_crit_nest == 0) {
        s_crit_primask = primask;
    }
    s_crit_nest++;
}

void osal_exit_critical(void)
{
    if (s_crit_nest == 0) {
        return; /* 不對稱呼叫，保險 */
    }
    s_crit_nest--;
    if (s_crit_nest == 0) {
        if ((s_crit_primask & 0x1u) == 0u) {
            __enable_irq();
        }
    }
}

/* =========================================================
 * Task — bare-metal stub
 * ========================================================= */
osal_status_t osal_task_create(osal_task_t* out_task,
                               const char*  name,
                               osal_task_fn_t fn,
                               void*        arg,
                               uint32_t     stack_words,
                               uint32_t     priority)
{
    (void)name; (void)stack_words; (void)priority;
    if (out_task == NULL || fn == NULL) {
        return OSAL_ERR_PARAM;
    }
    /* bare-metal：不建立 thread；交由 app 主迴圈輪詢呼叫 fn */
    *out_task = (osal_task_t)fn;
    (void)arg;
    return OSAL_ERR_UNSUPPORT;
}

/* =========================================================
 * Mutex — bare-metal：單核心 + 主迴圈無搶占下幾乎不需要鎖。
 *         以 1 個 byte flag 模擬，主要為了介面一致性。
 * ========================================================= */
typedef struct {
    volatile uint8_t locked;
} osal_mutex_impl_t;

#define OSAL_MUTEX_POOL_SIZE  4
static osal_mutex_impl_t s_mutex_pool[OSAL_MUTEX_POOL_SIZE];
static uint8_t           s_mutex_used[OSAL_MUTEX_POOL_SIZE];

osal_status_t osal_mutex_create(osal_mutex_t* out_mtx)
{
    if (!out_mtx) return OSAL_ERR_PARAM;
    osal_enter_critical();
    for (int i = 0; i < OSAL_MUTEX_POOL_SIZE; i++) {
        if (!s_mutex_used[i]) {
            s_mutex_used[i] = 1;
            s_mutex_pool[i].locked = 0;
            osal_exit_critical();
            *out_mtx = &s_mutex_pool[i];
            return OSAL_OK;
        }
    }
    osal_exit_critical();
    return OSAL_ERR_NOMEM;
}

osal_status_t osal_mutex_lock(osal_mutex_t mtx, uint32_t timeout_ms)
{
    osal_mutex_impl_t* m = (osal_mutex_impl_t*)mtx;
    if (!m) return OSAL_ERR_PARAM;
    uint32_t start = HAL_GetTick();
    for (;;) {
        osal_enter_critical();
        if (!m->locked) {
            m->locked = 1;
            osal_exit_critical();
            return OSAL_OK;
        }
        osal_exit_critical();
        if (timeout_ms == OSAL_NO_WAIT) return OSAL_ERR_TIMEOUT;
        if (timeout_ms != OSAL_WAIT_FOREVER &&
            (HAL_GetTick() - start) >= timeout_ms) {
            return OSAL_ERR_TIMEOUT;
        }
        /* bare-metal 無排程，spin 等 ISR 釋放 */
    }
}

osal_status_t osal_mutex_unlock(osal_mutex_t mtx)
{
    osal_mutex_impl_t* m = (osal_mutex_impl_t*)mtx;
    if (!m) return OSAL_ERR_PARAM;
    osal_enter_critical();
    m->locked = 0;
    osal_exit_critical();
    return OSAL_OK;
}

osal_status_t osal_mutex_delete(osal_mutex_t mtx)
{
    osal_mutex_impl_t* m = (osal_mutex_impl_t*)mtx;
    if (!m) return OSAL_ERR_PARAM;
    osal_enter_critical();
    for (int i = 0; i < OSAL_MUTEX_POOL_SIZE; i++) {
        if (&s_mutex_pool[i] == m) {
            s_mutex_used[i] = 0;
            s_mutex_pool[i].locked = 0;
            osal_exit_critical();
            return OSAL_OK;
        }
    }
    osal_exit_critical();
    return OSAL_ERR_PARAM;
}

/* =========================================================
 * Semaphore — 計數型
 * ========================================================= */
typedef struct {
    volatile uint32_t count;
    uint32_t          max;
} osal_sem_impl_t;

#define OSAL_SEM_POOL_SIZE  4
static osal_sem_impl_t s_sem_pool[OSAL_SEM_POOL_SIZE];
static uint8_t         s_sem_used[OSAL_SEM_POOL_SIZE];

osal_status_t osal_sem_create(osal_sem_t* out_sem, uint32_t max, uint32_t init)
{
    if (!out_sem || max == 0 || init > max) return OSAL_ERR_PARAM;
    osal_enter_critical();
    for (int i = 0; i < OSAL_SEM_POOL_SIZE; i++) {
        if (!s_sem_used[i]) {
            s_sem_used[i] = 1;
            s_sem_pool[i].max   = max;
            s_sem_pool[i].count = init;
            osal_exit_critical();
            *out_sem = &s_sem_pool[i];
            return OSAL_OK;
        }
    }
    osal_exit_critical();
    return OSAL_ERR_NOMEM;
}

osal_status_t osal_sem_take(osal_sem_t sem, uint32_t timeout_ms)
{
    osal_sem_impl_t* s = (osal_sem_impl_t*)sem;
    if (!s) return OSAL_ERR_PARAM;
    uint32_t start = HAL_GetTick();
    for (;;) {
        osal_enter_critical();
        if (s->count > 0) {
            s->count--;
            osal_exit_critical();
            return OSAL_OK;
        }
        osal_exit_critical();
        if (timeout_ms == OSAL_NO_WAIT) return OSAL_ERR_TIMEOUT;
        if (timeout_ms != OSAL_WAIT_FOREVER &&
            (HAL_GetTick() - start) >= timeout_ms) {
            return OSAL_ERR_TIMEOUT;
        }
        /* spin；bare-metal 倚賴 ISR 中 osal_sem_give_isr() 增加 count */
    }
}

osal_status_t osal_sem_give(osal_sem_t sem)
{
    osal_sem_impl_t* s = (osal_sem_impl_t*)sem;
    if (!s) return OSAL_ERR_PARAM;
    osal_enter_critical();
    if (s->count < s->max) s->count++;
    osal_exit_critical();
    return OSAL_OK;
}

osal_status_t osal_sem_give_isr(osal_sem_t sem)
{
    /* bare-metal：ISR 與 thread 路徑相同；FreeRTOS 版本會差異化 */
    return osal_sem_give(sem);
}

osal_status_t osal_sem_delete(osal_sem_t sem)
{
    osal_sem_impl_t* s = (osal_sem_impl_t*)sem;
    if (!s) return OSAL_ERR_PARAM;
    osal_enter_critical();
    for (int i = 0; i < OSAL_SEM_POOL_SIZE; i++) {
        if (&s_sem_pool[i] == s) {
            s_sem_used[i] = 0;
            s->count = 0;
            osal_exit_critical();
            return OSAL_OK;
        }
    }
    osal_exit_critical();
    return OSAL_ERR_PARAM;
}

/* =========================================================
 * Queue — M3 才會啟用，這裡先回 UNSUPPORT
 * ========================================================= */
osal_status_t osal_queue_create(osal_queue_t* out_q, size_t item_size, size_t depth)
{
    (void)out_q; (void)item_size; (void)depth;
    return OSAL_ERR_UNSUPPORT;
}
osal_status_t osal_queue_send(osal_queue_t q, const void* item, uint32_t timeout_ms)
{
    (void)q; (void)item; (void)timeout_ms;
    return OSAL_ERR_UNSUPPORT;
}
osal_status_t osal_queue_send_isr(osal_queue_t q, const void* item)
{
    (void)q; (void)item;
    return OSAL_ERR_UNSUPPORT;
}
osal_status_t osal_queue_recv(osal_queue_t q, void* out_item, uint32_t timeout_ms)
{
    (void)q; (void)out_item; (void)timeout_ms;
    return OSAL_ERR_UNSUPPORT;
}
osal_status_t osal_queue_delete(osal_queue_t q)
{
    (void)q;
    return OSAL_ERR_UNSUPPORT;
}
