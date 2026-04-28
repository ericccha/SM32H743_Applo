# STM32 CMake 開發進階指南：深入理解 CMakeLists.txt

在 STM32 韌體開發中，當我們從簡單的點燈程式（LED Blink）邁向複雜的真實世界應用時，專案的規模與複雜度會急遽上升。雖然 STM32CubeMX 能幫我們產生基礎的初始化程式碼，但當涉及到**第三方函式庫的整合**、**硬體加速運算的啟用**、**不同編譯輸出的需求**甚至**多語言混編**時，我們就無可避免地必須去大幅修改專案的核心設定檔：`CMakeLists.txt`。

本文將透過四個真實的進階應用情境，來講解我們在什麼情況下必須修改 `CMakeLists.txt`，以及具體該如何修改。

---

## 為什麼需要修改 CMakeLists.txt？

`CMakeLists.txt` 就像是整個軟體專案的「大管家設定檔」。
如果沒有它，當我們增加幾百個檔案或需要特殊編譯參數時，我們必須在終端機手動輸入長達數百字的編譯指令（例如：`arm-none-eabi-gcc -I/middlewares -I/Core -DARM_MATH_CM7 main.c net.c ...`）。
透過修改 `CMakeLists.txt`，我們可以將錯綜複雜的檔案相依性、巨集定義和編譯參數全部整理好。每次只需要點擊「Build」或執行一條簡單的 CMake 指令，系統就會自動搞定一切。

接下來，我們將探討四種需要大幅修改 `CMakeLists.txt` 的常見情境。

---

## 情境一：加入外部大型函式庫 (例如：LwIP 實現 DNS/TCP)

### 背景情況
假設你想在專案中加入一套第三方的開源網路協議棧（如 LwIP），這類函式庫通常包含了數十甚至上百個 `.c` 實作檔，以及錯綜複雜的標頭檔（`.h`）目錄結構。

### 面臨的挑戰
你不可能在 `target_sources` 裡面一行一行手工輸入這上百個檔案的路徑。這不但容易出錯，也會讓 `CMakeLists.txt` 變得難以維護。此外，編譯器也必須要能找到這些檔案互相依賴的標頭檔。

### CMake 修改方案
我們可以使用 CMake 的 `file` 指令搭配 `GLOB_RECURSE` 來自動遞迴搜尋資料夾下的所有原始碼。接著再將這個變數引入目標，並透過 `target_include_directories` 新增搜尋路徑。

```cmake
# 1. 告訴 CMake 把這資料夾底下所有的 .c 掃出來存成變數 NETWORK_SOURCES
file(GLOB_RECURSE NETWORK_SOURCES "Middlewares/MyNetwork/*.c")

target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/Src/main.c
    ${NETWORK_SOURCES}  # 一次把所有網路相關的 .c 自動掛載進來
)

# 2. 告訴編譯器這些網路庫的標頭檔 (.h) 在哪裡找
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Middlewares/MyNetwork/src/include
    Middlewares/MyNetwork/src/include/ipv4
)
```

---

## 情境二：啟用硬體加速與連結靜態庫 (例如：麥克風收音與 FFT 運算)

### 背景情況
STM32H743 具備硬體浮點運算單元 (FPU) 以及強大的 DSP (數位訊號處理) 能力。如果你接了一個 I2S 麥克風，想把收進來的聲音即時做頻率分析 (FFT 計算)，我們會需要使用 ARM 官方的 `CMSIS-DSP` 函式庫。

### 面臨的挑戰
`CMSIS-DSP` 等底層庫通常需要編譯器知道你的 MCU 架構（為了開啟最優化的組語實作）。同時，你不只需要加入原始碼，有些庫為了保護智慧財產權或是為了編譯速度，會直接提供編譯好的二進制「靜態函式庫 (.a 檔)」讓你連結。

### CMake 修改方案
我們需要透過 `target_compile_definitions` 傳遞全域巨集給所有 C 程式，並透過 `target_link_libraries` 將外部的靜態庫與我們的專案連結起來。

```cmake
# 1. 定義全域巨集，讓整支程式知道我們身處 Cortex-M7 環境，並啟動 FPU
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    ARM_MATH_CM7
    __FPU_PRESENT=1
)

# 2. 連結預先編譯好的 DSP 靜態數學運算庫 (.a)
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx
    # 連結 DSP 庫後，你的 C 程式才可以呼叫 arm_cfft_f32()
    ${CMAKE_SOURCE_DIR}/Drivers/CMSIS/Lib/GCC/libarm_cortexM7lfdp_math.a 
)
```

---

## 情境三：產出不同的韌體格式供量產與 OTA 使用

### 背景情況
預設情況下，開發階段產出的執行檔是 `.elf` 檔。這個檔案包含了豐沛的除錯資訊，檔案體積巨大，只能用除錯器 (如 ST-Link) 搭配 IDE 使用。但當產品要進到生產線燒錄，或是要透過網路進行遠端韌體更新 (OTA) 時，我們需要的是純粹的二進制資料 (`.bin`) 或十六進位文字檔 (`.hex`)。

### 面臨的挑戰
這些檔案格式轉換並不是 C 語言編譯器內建的工作，而是需要呼叫額外的工具程式（如 `objcopy`）來處理。

### CMake 修改方案
我們可以使用 `add_custom_command`，在編譯器順利產出 `.elf` 檔案之後 (`POST_BUILD`)，自動執行外部工具進行轉檔。

```cmake
# 使用 objcopy 將臃腫的 .elf 轉換成量產與 OTA 專用的精簡 .hex 和 .bin
add_custom_command(TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:${CMAKE_PROJECT_NAME}> ${CMAKE_PROJECT_NAME}.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${CMAKE_PROJECT_NAME}> ${CMAKE_PROJECT_NAME}.bin
    COMMENT "Generating .hex and .bin files for OTA flashing..."
)
```

---

## 情境 四：在單晶片上實現物件導向 (C 與 C++ 混編)

### 背景情況
當專案規模龐大，元件變多（例如同時要控制多個連線狀態、感測器生命週期等）時，使用純 C 語言管理結構體（Struct）與函式指標會開始顯得凌亂且難以維護。此時，許多工程師會選擇引入 C++ 的 `class` (類別) 等物件導向特性來封裝程式碼。

### 面臨的挑戰
預設的 CMake 設定通常只支援 C 語言與組合語言(ASM)，並不知道如何處理後綴為 `.cpp` 的檔案。

### CMake 修改方案
我們必須明確告知 CMake 我們要啟用 C++ 的支援，同時設定期望的 C++ 標準，然後才能把 `.cpp` 原始碼加入編譯行列中。

```cmake
# 1. 啟用 C++ 語言支援 (加入 CXX)
enable_language(C CXX ASM)

# 2. 設定專案使用的 C++ 標準 (例如 C++14)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Core/Src/main.c
    # 把 C++ 檔案掛進來，CMake 就會自動呼叫 G++ 幫你編譯它
    Core/Src/mic_sensor.cpp  
)
```

## 結語
在單純體驗 HAL 庫的階段，我們或許可以不用太在乎 `CMakeLists.txt`。但當你的目標是走向能夠量產、具備複雜網路協定或是多媒體演算法的專業韌體專案時，熟練掌握 `CMakeLists.txt` 的撰寫與修改，將是開發歷程中不可或缺的基石。

---

## 深度解析：從韌體 (FW) 與編譯本質 (Build Chain) 看這些修改

你可能會好奇：「為什麼非得需要這些檔案或參數？用 CMake 是『絕對必要 (必須)』還是只是『比較方便』？這在整個 Build Code 的連鎖反應中代表著什麼運作機制？」

### 一個核心觀念：CMake 永遠是「方便」，但它方便到「不可或缺」
從最底層的編譯本質來看，**CMake 中所有的設定都是非必要的（它只是一個高級管家）**。
無論多複雜的專案，你永遠可以手動打開終端機 (Terminal)，敲打數萬字的 `arm-none-eabi-gcc` 指令，把每一個 `.c` 一個個變成 `.obj`，最後再連結起來並附上所有路徑旗標 (`-I`, `-L`, `-D`...)。
但是，當專案超過 5 到 10 個檔案時，手動打指令或寫 Bat 檔會讓人崩潰。CMake 其實就是一個**「編譯指令人工智慧」**，你告訴它高階的規則，它幫你在底層產生那幾萬字的終端機指令去驅動真正的苦力——編譯器（GCC）與連結器（Linker）。

以下我們從韌體視角與編譯本質，剖析這四個情境的連鎖反應：

### 情境一：加入外部大型函式庫 (LwIP)
*   **FW 的角度**：網路牽涉到封包解析、狀態記憶，動輒上百個 `.c` 檔與錯綜複雜的資料夾結構。
*   **Build Code 的連鎖反應**：編譯器 (Compiler) 其實是「單工作業」的。100 個 `.c` 檔，代表 GCC 必須被精準呼叫 100 次，轉換出 100 顆 `.obj` 齒輪，最後再交給連結器 (Linker) 拼裝。只要有任何一個 `.obj` 找不到對應的 `.h`，就會爆出 `implicit declaration` 或 `unknown type` 的錯誤。
*   **CMake 的角色 (方便，但人類極難取代)**：如果你不用 CMake 的 `target_sources`，你就得手寫 100 次編譯指令。CMake 更厲害的是**「增量編譯 (Incremental Build)」**的連鎖反應：它在底層會建立依賴樹 (Dependency Tree)，如果你今天只改了 1 個 `.c`，它只會呼叫 GCC 重新編譯那 1 個檔案，幫你把編譯時間從 1 分鐘狂降到 1 秒鐘。

### 情境二：啟用硬體加速與靜態庫 (.a) / 巨集 (Macro)
*   **FW 的角度**：STM32H7 晶片裡有一塊寶貴的 FPU (硬體浮點運算) 矽電路。如果 C 程式不知道有這塊電路，它就會傻傻地用軟體演算法去「模擬」小數點計算，超級佔用 CPU 效能。我們需要一個「全域開關」。另一個是 DSP 數學庫，它是別人已經寫好、並打包成看不見原始碼的黑盒子 `.a` 檔。
*   **Build Code 的連鎖反應**：
    1. **預處理階段 (Preprocessor)**：CMake 裡的 `target_compile_definitions` 產生的連鎖反應，等同於在專案中**每一支** `.c` 檔的最頂端，瞬間且強制地插入了一句 `#define __FPU_PRESENT 1`，讓所有底層暫存器被解鎖。
    2. **連結階段 (Linker)**：GCC 先把你的代碼譯成機器碼。但當遇到 `arm_cfft_f32()`（傅立葉轉換）時，GCC 會說「我不知道這是什麼」。這時，Linker 登場發揮作用，它會拿著 CMake 餵給它的 `.a` 檔 (圖書館)，進去找出那一頁傅立葉轉換的機器碼，將它「無縫接軌」回你的最終韌體。
*   **CMake 的角色 (極度方便防呆)**：依靠它來廣播巨集，確保沒有任何一支 `.c` 檔因為漏掉定義而導致軟體模擬的小數點災難。

### 情境三：產出 .bin / .hex (供 OTA/量產使用)
*   **FW 的角度**：編譯出來的原始產物 `.elf` 檔，像是「包含導演解說、分鏡表的藍光母帶」。它專門生給 VS Code 等除錯器看的，裡面記載了記憶體對應到了 main.c 的第幾行。但 MCU 電路板上的 Flash Memory 非常單純，它只懂冰冷的 0 與 1。OTA 更新或產廠燒錄，需要的是極致輕量的「純淨指令 (.bin)」。
*   **Build Code 的連鎖反應**：C 語言正常的編譯連鎖反應到了生成 `.elf` 就結束了。編譯器 (GCC) 不負責做 `.bin`！我們必須在編譯徹底結束後，呼叫一把「手術刀 (`objcopy`)」，把 `.elf` 解剖，狠心刪除所有除錯資訊 (Debug symbols)，僅僅切下 `.text` (代碼) 和 `.data` (變數)。
*   **CMake 的角色 (方便的自動化)**：透過 `POST_BUILD` 鉤子，讓這個「拔除除錯資訊、產生純淨產物」的動作完全自動化，保證工程師每次按下編譯，出來的檔案絕對能直接去產線燒錄。

### 情境四：C 與 C++ 混編
*   **FW 的角度**：當你正在開發複雜的車載資訊或穿戴式裝置時，用 C 語言的 struct 和指標來管理幾十種感測器狀態已經難以負荷，你想引入 C++ 的「物件導向、封裝、繼承」。
*   **Build Code 的連鎖反應**：一般的 C 編譯器 (`gcc`) 看不懂 `class` 或 `namespace`，會爆出嚴重語法錯誤。你的世界裡現在多出了一個 C++ 編譯器 (`g++`)。然而，最恐怖的連鎖反應在於 C++ 的「Name Mangling (函式名稱修飾)」——C++ 為了實作函式多載，會偷偷把你寫的 `void init()` 在底層竄改成 `_Z4initv` 等奇怪的名字。如果你沒處理好，C 語言呼叫 C++ 的程式時，連結器 (Linker) 完全拼不起來。
*   **CMake 的角色 (強烈建議一定要用它)**：如果要人類去手動調度「檔案 A 派 gcc 編譯、檔案 B 派 g++ 編譯，並且掛上 C++11 的函式庫尋找路徑，最後呼叫正確的連結器」，這絕對是指令列災難。CMake 的 `enable_language(CXX)` 就像施了魔法，幫你隱藏了背後編譯器派發與協調的浩大工程。