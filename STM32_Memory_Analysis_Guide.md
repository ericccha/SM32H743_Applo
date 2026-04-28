# STM32 記憶體資源分析學習計畫

> 目標：給定任意功能，能獨立回答「它佔了多少 Flash / RAM、呼叫了幾層哪些函式、哪些 HAL 模組被拉進來」。

---

## 專案現況基準（SM32H743_Applo）

| 區段 | 大小 | 對應記憶體 |
|---|---|---|
| `text` | 8,040 B | Flash（程式碼 + rodata） |
| `data` | 16 B | Flash 儲存 → 開機複製到 RAM |
| `bss` | 1,568 B | RAM（未初始化全域變數） |
| **Flash 總計** | **8,056 B** | ~8 KB / 2,048 KB |
| **RAM 總計** | **1,584 B** | ~1.5 KB / 1,024 KB |

### Flash 前五大消費者

| 函式 | 大小 | 來源模組 |
|---|---|---|
| `HAL_GPIO_Init` | 884 B | HAL GPIO |
| `HAL_RCC_ClockConfig` | 876 B | HAL RCC |
| `HAL_RCC_GetSysClockFreq` | 756 B | HAL RCC |
| `SystemInit` | 320 B | CMSIS |
| `SystemClock_Config` | 244 B | main.c（你的程式碼） |

### RAM 符號清單

| 符號 | 大小 | 類型 | 說明 |
|---|---|---|---|
| `object.0` | 24 B | bss | newlib reent 結構（因 sysmem.c 被動引入） |
| `SystemCoreClock` | 4 B | data | CMSIS 時脈變數 |
| `SystemD2Clock` | 4 B | data | D2 domain 時脈 |
| `uwTick` | 4 B | bss | HAL SysTick 計數器 |
| `uwTickPrio` | 4 B | data | SysTick 中斷優先級 |
| `uwTickFreq` | 1 B | data | SysTick 頻率設定 |
| `completed.1` | 1 B | bss | newlib 內部旗標 |

---

## 工具速查表

```powershell
$ELF = "build/Debug/SM32H743_Applo.elf"

# 記憶體總覽
arm-none-eabi-size $ELF

# Flash 符號（前 30 大）
arm-none-eabi-nm --print-size --size-sort --radix=d $ELF | Select-String " [Tt] " | Select-Object -Last 30

# RAM 符號（前 30 大）
arm-none-eabi-nm --print-size --size-sort --radix=d $ELF | Select-String " [BbDd] " | Select-Object -Last 30

# .map 檔 Archive member 區塊（誰拉進誰）
Get-Content build/Debug/SM32H743_Applo.map | Select-Object -First 80

# 反組譯特定函式
arm-none-eabi-objdump -d $ELF | Select-String -A 40 "<main>:"
```

---

## 階段 1 — 讀懂工具輸出（建議 1-2 天）

### 概念：三個區段的差異

```
Flash (唯讀)          RAM (可讀寫)
┌──────────┐         ┌──────────┐
│  .text   │  程式碼  │  .data   │ ← 開機從 Flash 複製過來
│ (8040 B) │         │  (16 B)  │
├──────────┤         ├──────────┤
│  .data   │ 初始值   │  .bss    │ ← 全部清零，不佔 Flash
│  (16 B)  │ 備份     │ (1568 B) │
└──────────┘         └──────────┘
```

### 實驗 1-A：移除 MPU_Config 觀察變化

1. 在 `main.c` 註解掉 `MPU_Config()` 的呼叫與函式本體
2. 重新 build
3. 再跑 `arm-none-eabi-size`
4. 預期 `text` 減少約 **240 B**（`HAL_MPU_Disable` 48B + `HAL_MPU_Enable` 64B + `HAL_MPU_ConfigRegion` 128B）

### 實驗 1-B：移除 LED_Blink_Custom 觀察變化

1. 把 `while(1)` 內的 `LED_Blink_Custom(3000, 200)` 移除
2. 重新 build，比較 `text` 數字
3. 差值就是 `LED_Blink_Custom`（56B）+ 它內部呼叫的函式

---

## 階段 2 — 符號大小分析（建議 2-3 天）

### 目標：建立「程式碼 ↔ 記憶體數字」的直覺

### 實驗 2-A：加入新函式觀察新符號出現

```c
// 在 while(1) 裡加入：
HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_1);
HAL_Delay(500);
```

Build 後執行：
```powershell
arm-none-eabi-nm --print-size --size-sort --radix=d build/Debug/SM32H743_Applo.elf `
  | Select-String " [Tt] " | Select-Object -Last 20
```

觀察：`HAL_GPIO_TogglePin` 和 `HAL_Delay` 是否出現在清單中？

### 實驗 2-B：閱讀 HAL 原始碼對照大小

開啟 [Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_gpio.c](Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_gpio.c)，找到 `HAL_GPIO_Init`：
- 數一數程式碼行數，理解為什麼它要 884B
- 它在做：配置 GPIO 模式、速度、上下拉、AF，還要處理 EXTI 中斷設定

---

## 階段 3 — 呼叫鏈分析（建議 3-5 天）

### 3-A：手繪呼叫樹

根據你的 `main.c`，完整呼叫樹如下：

```
main()                                          (32 B)
 ├─ MPU_Config()                                (88 B)
 │    ├─ HAL_MPU_Disable()                      (48 B)
 │    ├─ HAL_MPU_ConfigRegion()                 (128 B)
 │    └─ HAL_MPU_Enable()                       (64 B)
 ├─ HAL_Init()                                  (120 B)
 │    ├─ HAL_MspInit()                          (52 B)
 │    └─ HAL_SYSTICK_Config()                   (24 B)
 ├─ SystemClock_Config()                        (244 B)
 │    ├─ HAL_PWREx_ConfigSupply()               (116 B)
 │    ├─ HAL_RCC_OscConfig()                    (? B) ← 練習：自己 nm 查
 │    └─ HAL_RCC_ClockConfig()                  (876 B)
 │         └─ HAL_RCC_GetSysClockFreq()         (756 B)
 ├─ MX_GPIO_Init()                              (168 B)
 │    ├─ HAL_GPIO_WritePin()                    (50 B)
 │    └─ HAL_GPIO_Init()                        (884 B)
 └─ LED_Blink_Custom()  [loop]                  (56 B)
      ├─ HAL_GPIO_WritePin()                    (已計算，不重複)
      └─ HAL_Delay()                            (? B) ← 練習：自己 nm 查
```

### 3-B：用 objdump 驗證呼叫鏈

```powershell
# 看 MX_GPIO_Init 的反組譯，確認它呼叫了哪些 bl 指令
arm-none-eabi-objdump -d build/Debug/SM32H743_Applo.elf | Select-String -B 2 -A 50 "<MX_GPIO_Init>"
```

找到 `bl` 指令後面的目標地址，對照 `nm` 輸出的地址欄位，就能確認呼叫目標。

### 3-C：理解 .map 的 Archive member 區塊

你的 `.map` 顯示的被動引入鏈：

```
你的程式碼
 └─ sysmem.c.obj
      └─ 需要 __errno
           └─ 拉進 libg_nano.a(libc_a-errno.o)
                └─ 拉進 libc_a-reent.o (errno)
                     └─ 拉進 libc_a-closer.o (_close_r)
                          └─ ... → 最終拉進 libc_a-sbrkr.o (_sbrk)
```

**結論**：`libg_nano`（newlib-nano）整條鏈是因為 `sysmem.c` 裡的 heap 管理被拉進來的，**不是因為你用了 printf**。

---

## 階段 4 — 差異分析法（進階）

這是最實用的量測技能：**兩次 build 做 diff，精確測量一個功能的代價**。

```powershell
$ELF = "build/Debug/SM32H743_Applo.elf"

# Step 1: Build 基準版（移除要測量的功能），輸出符號表
arm-none-eabi-nm --print-size --size-sort --radix=d $ELF > symbols_baseline.txt

# Step 2: 加入功能後重新 Build，輸出符號表
arm-none-eabi-nm --print-size --size-sort --radix=d $ELF > symbols_with_feature.txt

# Step 3: 比較差異（只看新增的符號）
Compare-Object (Get-Content symbols_baseline.txt) (Get-Content symbols_with_feature.txt) `
  | Where-Object { $_.SideIndicator -eq "=>" }
```

### 練習題

用差異分析法回答以下問題：

- [ ] `LED_Blink_Custom()` 這個功能共引入了多少 bytes 的新符號？
- [ ] 如果改用 `HAL_GPIO_TogglePin` 取代兩次 `HAL_GPIO_WritePin`，Flash 佔用是增加還是減少？
- [ ] 加入 `HAL_Delay()` 本身有多大？它有沒有引入其他依賴？

---

## 學習里程碑 Checklist

| # | 里程碑 | 驗證方式 |
|---|---|---|
| 1 | 能解釋 `text` / `data` / `bss` 各放什麼 | 對照本文的區段圖，口頭說明 |
| 2 | 能算出「bss = 1568B」裡面是什麼 | 用 `nm grep " [Bb] "` 加總驗算，找出哪裡來的 |
| 3 | 能手繪「只閃一顆 LED」的最小呼叫樹 | 列出所有符號並加總 Flash 大小 |
| 4 | 能用差異法量測新增功能的代價 | 實作 baseline vs feature 的 nm diff |
| 5 | 能解釋為什麼 `libg_nano` 被拉進來 | 從 `.map` 追 `sysmem.c → _sbrk → malloc` 這條鏈 |
| 6 | 能從反組譯確認一個函式的實際呼叫目標 | 用 `objdump` 找 `bl` 指令並對照地址 |

---

## 參考：本專案已確認使用的 HAL 模組

| HAL 模組 | 使用的函式 | Flash 佔用 |
|---|---|---|
| HAL RCC | `HAL_RCC_ClockConfig`, `HAL_RCC_GetSysClockFreq`, `HAL_RCC_OscConfig` | ~1,636+ B |
| HAL GPIO | `HAL_GPIO_Init`, `HAL_GPIO_WritePin` | ~934 B |
| HAL PWR | `HAL_PWREx_ConfigSupply` | 116 B |
| HAL CORTEX | `HAL_MPU_Disable/Enable/ConfigRegion`, `HAL_NVIC_*`, `HAL_SYSTICK_Config` | ~340 B |
| HAL | `HAL_Init`, `HAL_GetREVID`, `HAL_MspInit` | ~204 B |

**未使用（未被拉進 ELF）**：UART、SPI、I2C、TIM、ADC 等全部外設 HAL。
