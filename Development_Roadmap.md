# STM32H743 Audio + UART AI 控制 — 階段性開發路線圖

> 目標：在 STM32H743 上做出「Mic 錄音 → AI 音效處理 → 播放」並用 UART 控制，最終加上 GUI。
>
> 原則：**每階段都能單獨驗證、可回退**。先「錄完再播」(模式 B) 排除 echo，再進「即時 pass-through」(模式 A)。

---

## 系統架構（5 層）

```
┌─────────────────────────────────────────────────┐
│ Layer 5: App         主迴圈 / 狀態機             │
├─────────────────────────────────────────────────┤
│ Layer 4: Service     audio_service / ctrl_svc   │
├─────────────────────────────────────────────────┤
│ Layer 3: Middleware  ring_buffer / pipeline /   │
│                      effects / cli              │
├─────────────────────────────────────────────────┤
│ Layer 2: BSP         audio_in / audio_out /     │
│                      uart_drv / led_drv         │
├─────────────────────────────────────────────────┤
│ Layer 1: HAL/CMSIS   ST 提供（不改）             │
└─────────────────────────────────────────────────┘
```

最終資料夾結構：

```
Core/
├── Inc/, Src/         (CubeMX 產生)
├── Bsp/               ← Layer 2
├── Middleware/        ← Layer 3
│   └── effects/
├── Service/           ← Layer 4
└── App/               ← Layer 5
```

---

## 階段總覽

| 階段 | 名稱 | 主要驗證 | 模式 |
|---|---|---|---|
| **P0** | Baseline + map 檔分析 | LED blinky、map 四大區段 | — |
| **P1** | UART 命令控制 LED | uart_drv + cli + ring buffer | — |
| **P2a** | Mic 錄音到 buffer | audio_in + DMA + section 配置 | B |
| **P2b** | 播放 buffer | audio_out + DMA | B |
| **P2c** | 錄完→播放串聯 | 端到端音訊鏈 | B |
| **P3** | UART 觸發錄/播 + 效果 (gain/EQ) | effect 介面、ctrl_service | B |
| **P4** | 即時 pass-through (戴耳機) | ring buffer 即時、低延遲 | A |
| **P5** | AI 推論整合 | CMSIS-NN / X-CUBE-AI | B/A |
| **P6** | GUI 控制（PC 端 + binary protocol） | gui_proto / 波形視覺化 | — |

---

## P0：Baseline + Map 檔分析 ✅（已完成）

### 修改
- [x] toolchain 加 `-Wl,-Map=...,--cref --gc-sections --print-memory-usage`
- [x] CMakeLists 加 POST_BUILD `arm-none-eabi-size -A -x`

### 驗證
- [x] LED blinky 燒錄正常閃
- [x] `build/Debug/SM32H743_Applo.map` > 200 KB
- [x] map 含四大區段：Archive included / Discarded / memory map / Cross Reference

### 產出
- baseline ELF + map
- 對 section、ld script、靜態庫拉入機制有概念

---

## P1：UART 命令控制 LED

### 目的
- 建立 Layer 2 / Layer 3 / Layer 4 三層雛形
- 驗證 UART DMA RX (idle line) + ring buffer + cli 解析

### 修改步驟

1. **CubeMX**：啟用一個 USART（建議 USART3 + DMA RX/TX）→ 產生程式碼
2. **新增 Layer 3** `Core/Middleware/ring_buffer.h/c`
   - SPSC lock-free，size = 2^n
   - API: `rb_init / rb_write / rb_read / rb_used / rb_free`
3. **新增 Layer 2** `Core/Bsp/uart_drv.h/c`
   - DMA circular RX + IDLE line 中斷
   - DMA TX 非阻塞
   - 對外不暴露 HAL：`uart_drv_init / uart_drv_send / uart_drv_set_rx_cb`
4. **新增 Layer 3** `Core/Middleware/cli.h/c`
   - 收字元、組行、解析、分派 command
   - `cli_register("led on", &cb)` / `cli_register("led off", &cb)`
5. **新增 Layer 4** `Core/Service/ctrl_service.c`
   - 把 cli 命令對應到 `led_drv`
6. **更新** `CMakeLists.txt` 把新檔加入 `target_sources`、`target_include_directories`

### 驗證

- [ ] 編譯通過、map > 200 KB
- [ ] PuTTY/serial 送 `led on\n` → LED 亮
- [ ] 送 `led off\n` → LED 滅
- [ ] 送 `help\n` → 列出可用命令
- [ ] 連續快速送命令不漏（DMA + ring buffer 健全性）
- [ ] 用邏輯分析儀或 `SystemView` 確認 ISR 不做重活

### 產出
- 通用 ring_buffer.c（之後 audio 也會用）
- 完整 uart_drv（DMA + IDLE）
- cli framework（之後 mic 控制也用它）

---

## P2a：Mic 錄音到 Buffer

### 目的
- 驗證 mic → ADC/SAI → DMA → 大 buffer 通路
- 練習 ld script 配置 audio_buffer 到 AXI SRAM
- 處理 D-cache + DMA coherency

### 前置決定

| 項目 | 選擇 |
|---|---|
| Mic 介面 | I2S/SAI 數位 mic（建議）或 ADC 類比 mic |
| 取樣率 | 16 kHz（語音）或 48 kHz（音樂） |
| 位元深度 | 16-bit signed |
| 聲道 | mono |
| Buffer 長度 | 5 秒 @ 16 kHz mono = 160 KB |

### 修改步驟

1. **CubeMX**：啟用 SAI（或 I2S/ADC + DMA），DMA 設成 **circular** 或 **normal**（錄完即停用 normal）
2. **修改 ld script** `STM32H743XX_FLASH.ld`
   ```ld
   .audio_buffer (NOLOAD) :
   {
     . = ALIGN(32);
     *(.audio_buffer)
     *(.audio_buffer*)
     . = ALIGN(32);
   } >RAM
   ```
3. **MPU 設定**（main.c 開頭）：把 `0x24000000` 那段設成 **non-cacheable** 或 **write-through**，避免 DMA 看到舊資料
4. **新增 Layer 2** `Core/Bsp/audio_in.h/c`
   - `audio_in_init()`
   - `audio_in_start(int16_t* buf, size_t n_samples, void (*on_done)(void))`
   - `audio_in_stop()`
   - 內部處理 DMA 啟動 + TC 中斷
5. **新增 Layer 4** `Core/Service/audio_service.c` 雛形
   - `audio_state_t` 狀態機（IDLE / RECORDING / RECORDED）
   - `audio_record_start(secs)` / `audio_record_stop()`
6. **宣告全域 buffer**
   ```c
   __attribute__((section(".audio_buffer"), aligned(32)))
   int16_t g_audio_buf[16000 * 5];   // 5s @ 16kHz
   ```
7. **加 UART 命令**：`rec start` / `rec stop`

### 驗證

- [ ] map 檔 `.audio_buffer` 起始位址在 `0x24000000` 區
- [ ] `arm-none-eabi-size -A -x` 顯示新 section size 正確
- [ ] UART 下 `rec start` → 錄 5 秒後自動停（或手動 `rec stop`）
- [ ] **dump buffer 內容**：用 ST-Link Memory View 或 `dump binary memory rec.bin 0x24000000 0x24000000+0x4E20` 在 GDB 抓出來
- [ ] 把 dump 的 raw 用 Audacity 開啟（File→Import→Raw Data，16-bit signed PCM, 16 kHz, mono）→ 聽到自己說的話 ✅
- [ ] 確認沒有 cache coherency 問題（資料不是全 0、沒週期性 glitch）

### 產出
- 可錄音的 mic pipeline
- ld + MPU 設定完備
- 對 D-cache 有實際操作經驗

---

## P2b：播放 Buffer

### 目的
- 驗證 buffer → DMA → DAC/SAI → 喇叭/耳機通路

### 修改步驟

1. **CubeMX**：啟用 DAC（或 SAI Out / I2S Out）+ DMA TX
2. **新增 Layer 2** `Core/Bsp/audio_out.h/c`
   - `audio_out_init()`
   - `audio_out_play(const int16_t* buf, size_t n, void (*on_done)(void))`
   - `audio_out_stop()`
3. **擴充 audio_service**
   - `audio_play_start()` / `audio_play_stop()`
   - 狀態機加 PLAYING
   - 確保 RECORD 與 PLAY **互斥**（同一 service 函式檢查 state）
4. **加 UART 命令**：`play start` / `play stop`
5. **準備測試資料**：
   - 第一次測：把一個寫死的正弦波塞進 `g_audio_buf`，按 `play start` 應該聽到 1 kHz 嗶聲
   - 第二次測：直接播 P2a 錄好的內容

### 驗證

- [ ] 嗶聲測試：寫死 1 kHz 正弦波 → 喇叭聽到純音、無 glitch
- [ ] 用示波器/邏輯分析儀看 DAC 輸出波形正確
- [ ] 沒有 cache 問題（聲音不是斷斷續續）
- [ ] DMA TC 中斷後 service 狀態回到 IDLE

### 產出
- 可播音的 audio_out driver
- audio_service 雙模式狀態機

---

## P2c：錄完 → 播放 串聯 ⭐ 端到端

### 目的
- 完整 mic→buffer→speaker pipeline
- **完全分時**，沒有 echo 風險

### 修改步驟

1. **加 UART 命令**：`loop start` = 錄 N 秒 → 停 → 播 → 結束
2. **狀態機**：
   ```
   IDLE
     │ rec start
     ▼
   RECORDING ──(N秒到/rec stop)──▶ RECORDED
                                     │ play start
                                     ▼
                                  PLAYING ──(播完)──▶ IDLE
   ```
3. **保護**：在 RECORDING 拒絕 `play`，在 PLAYING 拒絕 `rec`

### 驗證

- [ ] `loop start` → 對 mic 講話 5 秒 → 自動播出 → **聽到自己的聲音** ✅
- [ ] **無 echo / 無嘯叫**（因為錄與播不同時）
- [ ] 中途送 `rec stop` 能提早停
- [ ] 反覆 loop 10 次無記憶體錯誤、無 hang

### 產出
- 端到端可運作的 audio chain
- **里程碑**：硬體與軟體鏈路全部驗證乾淨

---

## P3：效果 + ctrl 介面

### 目的
- 加入 effect plug-in 框架
- UART 即時改參數

### 修改步驟

1. **新增 Layer 3** `Core/Middleware/effects/effect_iface.h`
   ```c
   typedef struct effect_s {
       const char* name;
       void  (*init)(void* ctx);
       void  (*process)(void* ctx, const int16_t* in, int16_t* out, size_t n);
       void  (*set_param)(void* ctx, uint8_t id, float val);
       void* ctx;
   } effect_t;
   ```
2. **實作三個基本 effect**：
   - `effect_passthrough.c` — 直通（驗證框架）
   - `effect_gain.c` — 音量增減
   - `effect_eq.c` — 三段 EQ（用 CMSIS-DSP biquad）
3. **新增 Layer 3** `Core/Middleware/audio_pipeline.c`
   - `pipeline_set_effect(effect_t*)`
   - `pipeline_process(in, out, n)` 在 audio_service 播放路徑上呼叫
4. **改 audio_service play 路徑**：
   - 不直接送 buffer 給 DAC，而是先過 pipeline → 暫存 → DAC
   - 或者在 DMA half/full 中斷裡 in-place 處理（小心 cache）
5. **擴充 cli**：
   - `effect set <name>` → `pipeline_set_effect`
   - `effect param <id> <val>`

### 驗證

- [ ] `effect set passthrough` + `play` → 聽起來跟原音一致
- [ ] `effect set gain` + `effect param 0 2.0` → 音量大兩倍
- [ ] `effect set eq` + 改參數 → 高音/低音變化明顯
- [ ] 切換 effect 不卡頓、不爆音
- [ ] FLASH/RAM 使用率（看 `--print-memory-usage`）合理

### 產出
- 可擴充的 effect 框架（之後 AI 也照這介面塞）
- 即時參數調整能力

---

## P4：即時 Pass-through (模式 A)

### ⚠️ 前置條件
- 必須**戴耳機**測試，或 mic 與 speaker 物理隔離
- 否則必有聲學回授嘯叫

### 目的
- 切換到 mic→effect→speaker 同步運作
- 練 ring buffer + DMA double-buffer + low-latency

### 修改步驟

1. **新增 Layer 4** `audio_service_realtime.c`
   - 啟動 audio_in DMA **circular**（不停）
   - 啟動 audio_out DMA **circular**（不停）
   - DMA HT/TC 中斷裡：
     - audio_in 滿一半 → 從 in_buf 拿出來 → pipeline_process → 寫進 out_buf 對應半
2. **改成 ping-pong buffer**
   ```c
   __attribute__((section(".audio_buffer"), aligned(32)))
   int16_t g_in_buf[2 * BLOCK_SIZE];
   __attribute__((section(".audio_buffer"), aligned(32)))
   int16_t g_out_buf[2 * BLOCK_SIZE];
   ```
3. **加 UART 命令**：`mode realtime` / `mode loop`

### 驗證

- [ ] 戴耳機 + `mode realtime` + `effect set passthrough` → 講話幾乎即時聽到（< 20 ms 延遲）
- [ ] 切 effect 時不爆音
- [ ] 拔下耳機/打開 mic 朝 speaker → **預期會嘯叫**（這是物理現象，證明訊號鏈通了）
- [ ] CPU loading 用 SystemView 看不超過 60%

### 產出
- 即時 audio engine
- 對 latency / cache / DMA 同步有深刻理解

---

## P5：AI 推論整合

### 修改步驟

1. **選工具**：
   - **CMSIS-NN**：手刻層，輕量，適合小模型
   - **X-CUBE-AI**：把 .tflite/.onnx 自動轉 C，適合既有模型
2. **新增** `Core/Middleware/effects/effect_ai_xxx.c` 遵守 `effect_t` 介面
3. **模型放 FLASH**（或外部 QSPI Flash），用 `__attribute__((section(".rodata.ai_model")))`
4. **AI activations buffer 放 RAM**（一塊大的，可能要 RAM_D2）
5. **先用模式 B 測**（離線對 buffer 處理），再上模式 A

### 驗證

- [ ] 用一段已知音檔餵進去，輸出與 PC 端跑同模型結果**位元相同**或極接近
- [ ] CPU loading 在可接受範圍
- [ ] 加上 effect chain（AI + EQ）仍即時

### 產出
- 一個完整可換的 AI effect

---

## P6：GUI

### 修改步驟

1. **設計 binary protocol**（建議 COBS framing + CRC16）
   - 命令封包：`[type][id][len][payload][crc]`
   - 事件封包：mic level、狀態、波形
2. **新增 Layer 3** `Core/Middleware/gui_proto.c`（編解碼）
3. **新增 Layer 4** `Core/Service/gui_service.c`
   - 從 uart_drv 收 binary frame → decode → 分派
   - 把 audio level / 狀態 → encode → uart_drv_send
4. **PC 端 GUI**（Python + PyQt / Electron 都可）
   - serial port 連 STM32
   - 顯示波形、音量條
   - 按鈕切 effect、滑桿調參數

### 驗證

- [ ] GUI 連線後能看到即時音量條
- [ ] GUI 按鈕切換 effect，板子實際生效
- [ ] 拔線重連能 recover
- [ ] 同時用 UART CLI 與 GUI（共用 uart_drv）不打架（或設計成互斥）

### 產出
- 完整可演示的產品雛形

---

## 共用設計守則（每階段都要遵守）

| 守則 | 為什麼 |
|---|---|
| 上層不 include `stm32h7xx_hal.h` | 換 MCU / 寫 unit test 才容易 |
| ISR 只寫 ring buffer + set flag，不做重活 | 維持低 jitter |
| audio buffer 放 AXI SRAM 並對齊 32 byte | DMA + cache line |
| DMA buffer 區記憶體 MPU 設 non-cacheable 或手動 clean/invalidate | 避免 cache 髒資料 |
| effect 用 `effect_t` 介面，不直接 link 函式 | 可動態切換、可擴充 |
| 所有命令都從 cli 進入，不在 main.c 直接寫 | 方便 GUI 重用 |
| 每階段 commit 前跑 `--print-memory-usage` 看 FLASH/RAM | 早期發現膨脹 |
| ld script 改動後務必刪 build 資料夾重 configure | 避免 cache 不一致 |

---

## 進度追蹤

```
[x] P0  baseline + map
[ ] P1  UART command + ring buffer
[ ] P2a mic 錄音
[ ] P2b 播放
[ ] P2c 錄完→播 串聯  ⭐ 第一個重要 milestone
[ ] P3  effect 框架 + 基本效果
[ ] P4  即時 pass-through
[ ] P5  AI 推論
[ ] P6  GUI
```

---

## 風險點預警

| 階段 | 可能踩雷 | 對策 |
|---|---|---|
| P2a | D-cache 髒資料 → buffer 全 0 或亂碼 | MPU 設定 + `SCB_InvalidateDCache_by_Addr` |
| P2a | DMA 寫到 DTCM 不過去（部分 DMA controller 不能訪問 DTCM） | buffer 放 AXI SRAM (`0x24000000`) |
| P2b | DAC 取樣時鐘不準 → 音調偏 | 仔細算 PLL/SAI 時鐘樹 |
| P3 | effect process 在 ISR 太久 → underrun | 處理移到 main loop + ring buffer 解耦 |
| P4 | 嘯叫 | 戴耳機 / 物理隔離 |
| P5 | 模型太大塞不下 FLASH | 量化 / 剪枝 / 換小模型 |
| P6 | UART 同時 CLI + binary 互相干擾 | 設計切換命令或用兩個 UART |

---

## 參考資源

- [stm32-usart-uart-dma-rx-tx (MaJerle)](https://github.com/MaJerle/stm32-usart-uart-dma-rx-tx)
- STM32H743 Reference Manual (RM0433)
- AN4839 — STM32F7/H7 Cortex-M7 Cache 操作
- CMSIS-DSP / CMSIS-NN
- X-CUBE-AI 文件
