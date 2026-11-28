# CV1000 优化：`sh3_drc_movll_service` 扩展至全设备区读写，消除 72% 解释器回退

日期：2026-11-28。基线提交：`eff1f024`。实验提交：`341465f4`（Tag：`movll-io`）。

---

## 1. 优化依据与根因定位

在基线 `26adabb1`（`mmpork-idle-fix`）的 Xbox 360 Jasper 实机遥测中：
- `drc_work_execution`: `native_guest_cycles = 14,433,843` vs **`interpreter_guest_cycles = 37,916,847`（72.4% 的客机周期仍在 C++ 解释器执行）**。
- `drc_movll_service`: `handled = 6,929` vs **`rejected = 27,040`**。
- `fallback_origin`: `partial = 27,272`（`32,829,095` 客机周期，占解释器周期的 86.6%）。
- 精确回退操作码集中在：
  - `0x6022`（6,663 次，`class=handler`，读取除 `0x18000010` 和 `0x04000000` 之外的片上/外设寄存器）；
  - `0x2740`（5,649 次）、`0x2750`（3,728 次）、`0x2200`（2,377 次）、`0x2310`（2,330 次）等 `0x2xxx` 写设备/MMIO 指令。

原因在于 [`sh3_drc_movll_service.h`](file:///home/humor/src/Salvia/libretro/FBNeo/src/cpu/sh4/sh3_drc_movll_service.h) 对 `< 0xe0000000` 地址只放行 `0x6002` 读且限制在 `mirror_watch` 或 2 个硬编码的 32-bit 读地址，其余所有设备读写均被拒绝并触发 `exit_partial`，把 CPU 踢出 DRC 链回退到慢速 C++ 解释器。

---

## 2. 修改内容

1. **[`libretro/FBNeo/src/cpu/sh4/sh3_drc_movll_service.h`](file:///home/humor/src/Salvia/libretro/FBNeo/src/cpu/sh4/sh3_drc_movll_service.h)**：
   - 对 `address < 0xe0000000u`：
     - **读（`0x6000..0x6006`）**：保留对 `mirror_handler` 页严格的 `mirror_watch` 与 `idle_ram` 校验；对其他映射为硬件 Handler（`rmap < SH3_MAXHANDLER`）的外设/片上寄存器读请求，直接放行服务（同时保留 `sh3_device_reads[0..1]` 计数统计）。
     - **写（`0x2000..0x2006`）**：对映射为硬件 Handler（`wmap < SH3_MAXHANDLER`）的外设/片上寄存器写请求直接放行服务（RAM 写入依然走原生路径与 `CodeWriteCheck`，不进入设备写快速通道）。
   - 服务完成后直接返回 `true`，留在 `sh3_drc_dispatch_impl` 原生链式循环内执行。
2. **[`libretro/FBNeo/tests/sh3_movll_service/test.cpp`](file:///home/humor/src/Salvia/libretro/FBNeo/tests/sh3_movll_service/test.cpp)**：
   - 补充 `MemMapW` 模型及针对 `0x6000..0x6006` 外设读与 `0x2000..0x2006` 外设写的全指令差分验证，以及 RAM 写入拒绝用例。

---

## 3. 验证与构建物身份

1. **宿主 `sh3_movll_service` 单元测试**：`PASS 12498 idle/device service prologue/operand/alias/budget/IRQ and guarded rejection cases`。
2. **PPC QEMU `sh3_ppc` 差分套件**：`PASS 851662 cases compiled 775777 fallback 75885`（fallback 由 97,898 降至 75,885）。
3. **诊断版构建物（`SALVIA_FBNEO_DIAGNOSTICS 1`, Tag `movll-io`）**：
   - `fbneo.xex`: 34,865,152 bytes, SHA-256 `c26313343c89b10466ff3393ffacccb0e508bef56d4a25b128a7de3de7d74ee3`
   - `mmpork.xex`: 34,865,152 bytes, SHA-256 `8c582c70ce8f4eb5333b43d92f8da7e1d3c9cddef0d72e412b0b5332921dac0c`
   - `ddpsdoj.xex`: 34,865,152 bytes, SHA-256 `3ecfb5de3f64b54f6ff74973e10f829c73235cdd80bf10783f20b82b8d087fbd`

---

## 4. Xbox 360 Jasper 实机 A/B 对比（MMPork 第一关通关）

日志来源：[`cv1000-gpu-movll-io.log`](file:///home/humor/salvia-tests/cv1000-gpu-movll-io.log)（`13,674` 帧） vs 基线 `26adabb1`（`10,252` 帧）：

| 指标 | 基线 `26adabb1` | 实验 `341465f4` (`movll-io`) | 变化 |
| :--- | :---: | :---: | :---: |
| **`drc_movll_service` 放行 / 拒绝** | `6,929` / `27,040` | **`44,516` / `1,024`** | 放行 +542%，拒绝 **-96.2%** |
| **`partial` 退出次数 / 周期** | `27,272` / `32,829,095` | **`1,358` / `1,358`** | **-95.0% / -99.996%** |
| **`fallback_60_access class=handler`** | `6,897` | **`0`** | **彻底清零** |
| **解释器周期占比** | **72.4%** (`37,916,847`) | **9.0%** (`2,247,171`) | **大降 63.4 个百分点** |
| **外层 `drc_dispatch` 每帧调用** | `651.7` 次/帧 | **`220.1` 次/帧** | **-66.2%** |
| **均帧 `cpu_io`** | `10.820 ms` | **`9.683 ms`** | **-1.137 ms (-10.5%)** |
| **第 1758~1876 帧 `cpu_io` 39.89ms 慢帧** | 392 帧（峰值 40.84ms） | **消失** | 被移出 Top 8 慢帧 |

**遗留问题**：第一关 Boss 对话与金币雨区间（第 13,210~13,238 帧）暴露出 `worker_wait = 38.8~45.8 ms`（`cpu_io` 仅 `1.82~1.96 ms`），导致单帧总耗时 42.7~49.2 ms 及短暂 BGM 中断（音频拉伸触及 `tempo_min=0.280`）。下一轮将针对 `epic12` Blitter Worker 耗时（Boss 战 `worker_wait=45.8ms`）进行拆解优化。
