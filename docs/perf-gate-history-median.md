# perf 门改造：历史中值判据（设计稿 v1）

> 状态：**已批准并已落地**——批准词「批了，起 WP1」（2026-12-05）；WP1 代码＝`daa264e`、
> WP2 CI 翻转＝`ebfa687`、本文档＋README＝本笔。WP3 验证档：②回归反证＝变异实测已过
> （asset 通道 4× 减速→比值翻红 exit 1、ctrl 不动，还原复绿）；①环境反证与③历史数据档
> 待推送后自然轮次核对（bench-history 分支尚无 ctrl 条目 ⇒ 拦截豁免期，符合 §5 冷启动条款）。
> 背景证据：run 47397774835（`51580fd`）与 rerun 连续两轮 `perf (ubuntu-24.04)` 红于
> `asset_ns=24568/21819 (limit 20000)`；上批纯文档 `b77d67f` 同型红（21719）；此前六轮
> 基线 1300–1700ns；本机对照三连 1228ns。`fns_bench` 只链 `fns_kernel + fns_platform_null`
> （CMakeLists.txt:149-150），两轮红均无 kernel 语义改动＝**hosted runner 池级慢窗**。

## 1. 现状（三层，判据层级正好反了）

| 层 | 现状 | 问题 |
| --- | --- | --- |
| 二进制固定预算（`bench/fns_bench.cpp:45-51`，asset 20000 等 7 项） | **硬拦截**（exit 1＝job 红） | 环境极值 15–18× 直接击穿；真实功能级回归与池级慢窗在绝对值上不可分 |
| `scripts/bench_history.py --tolerance 0.30` | **只告警**（恒 exit 0） | 基线＝同平台**最近一条**（`find_baseline`），单点污染；无拦截能力 |
| ci.yml perf step 3 轮取中值＋二进制内 `median_sample` | 保留 | 慢窗是 job 全程性的，中值救不了（本轮实证） |

ci.yml:215-218 注释已自证：共享 runner 存在「半小时级整体变慢窗口（2× 基线）」——本轮观测到的
asset 通道尖峰（15–18×）远超该注释量级，池级退化比既记更重。

## 2. 设计目标与关键难点

- 目标：**真代码回归必红、环境慢窗不误红、无需人工 rerun 定性**。
- 关键难点＝单纯「当前值 vs 历史中值×(1+tolerance)」**挡不住本次故障形态**：环境极值
  21819 对基线中值 ~1400 ＝ +1500%，任何合理 tolerance 都误红；而「连续两轮都红才红」
  同样挡不住（本次两轮跨两 commit、跨数小时均超阈＝池级退化可持续数小时～天）。
- 结论＝拦截判据必须建立在**归一化比值**上：环境退化对同机所有 CPU 敏感通道**等比放大**，
  真实回归只放大被测通道。历史中值判据继续作主体框架，作用对象改为归一化指标。

## 3. 方案（推荐 B；A 为对比项）

### 3.1 公共骨架（A/B 同享）

- **历史中值基线**：`find_baseline` 从「最近一条」改为「同平台最近 N 条逐指标中值」
  （N 默认 10；有效样本 < 5 ⇒ 只告警不判红，防冷启动/池换代假红）。
- **两态开关，默认 legacy**：`bench_history.py` 新增 `--block-regression`（默认关＝维持
  现行「告警不拦截」）；`fns_bench` 新增环境变量 `FNS_BENCH_BUDGET=strict|off`
  （默认 `strict`＝本地手跑与既有消费者零变化；CI perf job 显式 `off`）。翻默认与
  移除旧拦截＝独立笔，待新判据积累 ≥2 周真数据后另裁（发布链开关默认 legacy 惯例）。
- **绝对值保留位**：`check_binary_size.py`（3MB）与 `rss_kb` 预算不动——内存量指标不受
  时间类慢窗影响，绝对判据可靠。
- 历史条目写入格式向后兼容：新增字段（归一化值/基线窗口大小），旧条目缺字段时按
  可用指标降级比较。

### 3.2 方案 B（推荐）：对照归一化 × 历史中值

- **对照通道**：`fns_bench` 新增 `ctrl_memcpy_ns`＝与 asset 同量纲的纯 libc 对照（64KiB
  memcpy × 同轮数，不经任何 kernel 代码），同受池级慢窗影响。实现≈20 行。
- **红判据**（`bench_history.py`，`--block-regression` 开启时生效）：
  `asset_ns/ctrl_memcpy_ns`（以及后续可为 dispatch/wire/config/metrics 各配对照比值）
  当前值 > 同平台最近 N 条比值中值 × (1 + tolerance) ⇒ exit 1。
  实现口径（WP1 落地时细化）：比值必须**逐行配对**——每轮 `fns_bench` 输出内
  asset/ctrl 相除后取中值（写盘字段 `asset_ctrl_ratio`）；两指标各自取中值再相除
  会拼出虚假比值（本机实证单行比值 1.6~3.0 抖动、错配值 1.72 可越过 1.69 拦截线）。
- **环境豁免自动成立**：机器慢 ⇒ 分子分母同倍 ⇒ 比值不动；真回归 ⇒ 仅分子动。
- **绝对预算降级**：CI 端 `FNS_BENCH_BUDGET=off` 后，二进制仍打印七项预算对照行＋超限
  告警（step summary 可见），不再决定退出码。
- 已知代价：对照通道自身若是 AVX/memcpy 实现敏感路径，编译器生成变化会同时挪分子分母
  （比值稳）；历史污染窗口（N 条里混入多数慢样本）由中值＋最小样本数条款兜住。

### 3.3 方案 A（对比）：纯历史中值＋持续性判据

- 红判据＝绝对预算超阈 **且** 同平台最近 K 条（含本次）全部超各自中值×(1+tol)。
- 挡不住本次故障（两轮连红跨两 commit 即满足 K=2 仍误红）；若加大 K ⇒ 真回归延迟 K 轮
  才拦。**不推荐**，列出仅为决策留痕。

### 3.4 否决项

- 迁移 self-hosted（Debian13/H255）跑 perf：机时挤占产品验证轮、失去 hosted 池换代隔离，
  且判据本身仍是绝对预算＝治标偏方向。否决。
- 加 tolerance/预算数值了事：＝ suppression 类修法，违「门修法走结构」惯例。否决。

## 4. 工作包与判据（批准后执行；代码/CI 分笔）

- **WP1 代码**（一笔）：`bench_history.py`（中值窗口 `--baseline-window`、`--block-regression`
  默认关、比值解析）＋`fns_bench.cpp`（对照通道＋`FNS_BENCH_BUDGET` 开关，默认 strict）＋
  脚本级单测（合成历史：中值窗口/最小样本/比值红绿/legacy 默认不拦截）。
  判据＝mac 本机 bench 三连比值稳定＋单测绿；变异必红＝人工把 asset 通道代码临时减速
  （或注入 sleep）→ 比值判据红而对照通道不动（反证归一化有效）。
- **WP2 CI 翻转**（独立一笔）：perf step `FNS_BENCH_BUDGET=off` ＋ `bench_history.py
  --block-regression --baseline-window 10`。**翻默认判据＝WP1 合入且 ≥2 轮自然 push 数据
  绿后执行**（本笔即翻转笔，用户已裁方向）。
- **WP3 验证档**：①环境反证＝若 ubuntu 池慢窗再现，新判据须绿（对照通道同步抬升）；
  ②回归反证＝WP1 变异件红；③历史数据档＝翻转后首两轮 summary 表比值列核对。
- **WP4 文档**：capability-matrix 或 README perf 段落记「绝对预算→归一化历史中值」契约
  变化＋ci.yml 注释更新（慢窗量级从 2× 修正为观测到的 15–18×）。

## 5. 风险与不变量

- 冷启动窗口（新比值字段历史 < 5 条）只告警不拦截＝短窗口内真回归依赖 review 兜底，
  与现状（纯告警）持平不更差。
- `--block-regression` 关闭时行为与现状逐字节一致（legacy 默认）。
- 历史分支 `bench-history` 写入路径不变（bench-history job 已接管 push），本稿不改其形态。
- Windows perf 通道同为 hosted（windows-2022），本轮绿；比值判据平台维度独立，互不遮蔽。

## 6. dated 事故档（2026-12-06）：`4c088bd` perf (windows-2022) 比值门拦截＝非产品回归，归测设缺陷

- 现场：CI run `47580859206` @`4c088bd`，job `perf (windows-2022)` id `145864736581`，
  `Benchmark and size budget` 步 `bench_history: BLOCKED——asset/ctrl 比值超历史中值容忍
  （真回归形态，非池级慢窗）`；`asset_over_ctrl` 本次 3.43 vs 窗口中值 1.18（+189.5%；本机按现存 `bench-history` 分支独立复算 1.17～1.20，窗口边界差异，判定不受影响）、
  `asset_ns` 3945.9 vs 1551.1（+154.4%，仅 ⚠️）。同 run 其余六本（unix×2／windows／quality／
  perf ubuntu／docs／Release）全绿。
- **非产品回归三证**：
  1. `4c088bd` 为 docs-only（`git diff 89d2eb3 4c088bd -- bench/ src/ include/ tools/
     CMakeLists.txt scripts/` 0 命中），`fns_bench` 与上一本绿的 `89d2eb3` 逐字节同源＝产品级
     回归在本笔物理不可能。
  2. 三轮原值（run 日志）：`asset_ns`＝4069.1 / 3945.9 / **1310.7**，`ctrl_memcpy_ns`＝
     1153.1 / 1151.9 / 1155.6（三轮恒定地板），startup/dispatch/wire/config/metrics 全为
     −7%～−15% 改善；第三轮 asset 直接回落历史正常带（1300–1800）＝双峰噪声，非阶跃回归。
  3. 同类 Windows asset 尖峰有先例：bench-history 分支 114 条 Windows 条目中 asset>3000 有
     2 条（`d3c3ba8` 4923.3、`f9463c4` 4497.4，均为 ctrl 上线前、绝对口径时代）。
- **测设缺陷定位（两条，修法须走结构，不加 tolerance／不加 suppression）**：
  - §3.2「环境退化等比放大分子分母」前提对本故障形态不成立：asset 通道每轮经
    `provider->load` 现场分配 + 拷贝 64 KiB（`bench/fns_bench.cpp:150-165`），ctrl 通道
    预分配缓冲纯 memcpy（`:205-219`）——分配器/页压力型慢窗只放大 asset，比值不豁免。
  - 拦截用「逐行配对比值取中值」在 3 样本双峰形态下失稳：2 慢 1 快时中值＝慢侧
    （本笔命中 3.53/3.43/1.13 → 中值 3.43，与 CI 汇总行逐字一致）。对照 `89d2eb3` 同 job：绝对指标 startup +41.4%
    仅 ⚠️、配对比值 1.15 正常 → 绿——拦截只认比值，本笔正是比值门首次实拦截即误拦。
- 处置：本笔红记为**门的已知缺陷**，不据此改产品码、不按 §3.4 扩 tolerance。修法候选
  （待裁后另笔落地）：a) 比值当前值改用多轮最小/低分位配对值（双峰噪声免疫，真阶跃回归
  最小值同样抬升）；b) 比值超阈时加 asset 地板对照（本次窗口 ≥1 轮落回地板即降级仅 ⚠️）；
  c) 连续两轮 push 同判才拦截（§3.3 已否决过连续判据的延迟问题，列此仅为完备）。

### 6.1 dated 复核（2026-12-06）：第二自然样本 @`f103434` 绿，反证本故障形态≠普通慢窗

- 现场：CI run `47595777030` @`f103434`（docs 两笔＝本节＋matrix #29 索引行），job
  `perf (windows-2022)` id `145912298937` → **success**，`bench_history: 无回归`；该 push
  per-job 七本全绿（unix×2／windows／quality／perf ubuntu／perf windows／bench-history）。
- 三轮原值（run 日志）：`asset_ns`＝706.2 / 574.2 / 583.5，`ctrl_memcpy_ns`＝477.3 / 470.1 /
  472.2 → 逐行配对比值 1.48 / 1.22 / 1.24，中值 **1.24** < 窗口中值 1.18 × 1.3 → 绿。
- **判读（关键区分）**：跨 run 看，两通道**同向缩放**——相对 `4c088bd` 的三轮地板，asset
  1310.7→574.2（2.28×）、ctrl 1153.1→470.1（2.45×），比值 1.13→1.24 基本不动＝§3.2
  「等比放大自动豁免」在**池级快慢换代**这个形态下确实成立。而 `4c088bd` 的红发生在
  **同一 job 内**：ctrl 三轮恒定（1151.9～1155.6，极差 0.3%）、asset 三轮双峰（3.1×
  跨度）＝单通道尖峰，比值门对该形态无豁免。两者不同型，不可用「本样本绿」代称慢窗假说被否。
- 结论：本节 §6 两条测设缺陷判定维持不变；修法 a/b/c 仍按用户裁定**挂起另笔**。`4c088bd`
  那本红账**不被顶绿覆写**（引用「main 绿」前仍须 per-job 分面）；本门的反向锚自此多一条
  Windows 快窗样本入 `bench-history` 分支。
