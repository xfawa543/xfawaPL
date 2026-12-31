# x3d 场景暗线问题记录（2026-08-08）

## 状态：已修复（2026-08-08，用户已批准内核改动）

**根因（已确认，决定性证据）**：暗像素命中点位于 box0/box1（x∈[1.2,1.8]）或 box1/box3（x∈[4.2,4.8]）重叠缝附近。bothneg `opSmoothUnion`(k=0.15) 在重叠区扭曲 union 场梯度 → `sdSceneNormal`（对 union 场做 h=0.003 中心差分）法线偏斜（顶面命中点 n≈(−0.52,0.68,0.52)，应为 (0,1,0)）→ `sdSceneAO` 沿斜法线探入缝内 → AO≈0.37、luma≈29（正常顶面 78-86）。

**修复**：命中点改为先 `sdNearestObj` 找最近对象（1×N 次 SDF，含 bound 剔除），法线用 `sdObjNormal` 在**最近单对象场**做 4-tap 中心差分（N+4 次，兑现 §7.3.4）；颜色取自同一最近对象 o[7]。

**验证**：
- OpenCL 自检全 PASS：sdSphere/sdBox/sdPrimitive/sdSceneMulti/sdNormal/sdShadow/sdLighting 全 0 mismatch；sdRender 768px 仅 35/768 在 FP 容差内（CPU≈GPU）。`x3d_selftest_out.log` 实测。
- 画面验证（x3d.exe 重建 2026/8/8 12:10:04，新 lib 12:09:40）：
  - Line A 区（capture x 455-505, y 435-490）：**17 → 0** 暗像素；Line B 区（x 610-715）：**17 → 0**。
  - 全局 client 带（y 419-538）：**238 → 36**；剩余 36 个位于 y≈503 水平带（x≈267-280、x≈520-532，min luma 25.4@(267,503)），是前景底部边缘 AO 阴影，**非**重叠缝对角线，目标外。
  - 像素级：模型验证 (457,412) luma 29.2→82.1、(461,418) 29.2→81.1、(619,412) 38.5→85.1、(656,427) 41.5→83.5。
- §7.4 六基准（test_3d_canvas/test_x3d_all_presets/test_api_camera_loop/animation_demo/xraphics_demo/free_roam_scene）：全部编译 OK、运行无错、截图非空（blue3D 像素 198k-815k）；孤立暗像素均呈水平文本/UI 带（y≈473-493），**无对角暗线特征**。
- 构建：`cmake --build ... --config Release --target xraphics` EXITCODE=0（build_seam_fix.log）；旧 lib 备份 `test\internal\xraphics.lib.bak_pre_seamfix`。

**改动文件**：`src/runtime/xraphics/renderer/opencl/OpenCLBackend.cpp` — kernel 新增 `sdNearestObj`、`sdObjNormal`，`sd_render` 命中分支改用之；CPU reference 新增 `sdObjEval` lambda、`sdSceneMultiRef` 逐对象 + bothneg smooth-union、最近对象法线/颜色。

## 问题现象
`C:\Users\Administrator\Desktop\test\bin\x3d.exe`（chk_iso 场景：4 个 3×3×3 立方体，见 `test\x3d.xf`）渲染出的画面上，立方体顶面存在单像素宽的暗色斜线（luma ≈25-55），模型重建无论如何都对不上。

## 已确认事实（勿改动以下结论，除非有新的决定性证据）

### 1. 捕获画面与坐标映射（已精确验证）
- 窗口 800×600，客户区 **784×561**。`capture_x3d.ps1` 用 `PrintWindow(2)=PW_CLIENTONLY` 抓到整窗口大小的位图（800×600）。
- 像素映射：**client x = capture x − 8，client y = capture y − 39**。
- 投影参数（天空梯度逐像素验证通过，误差 ±1）：
  - viewW = 8.919（fov=65°, posZ=7）
  - viewH = viewW × 561/784 = **6.383**（客户区宽高比，不是 6.69！）
  - pixelScale = 0.8，K = viewH×0.8 = 5.106
  - camera (0,3,7)，yaw=0，pitch=5
- 天空公式：t_sky=0.5(rd.y+1)，颜色 lerp(0.10,0.32)×(0.10,0.48)×(0.18,0.68)。

### 2. 场景几何（已确认）
- 4 个 box type=2，size=(3,3,3)，position=(0,-0.5,0)、(3,-0.5,0)、(0,-0.5,3)、(6,-0.5,0)，color=#223344。
- SDF：`sd_box_p` 半尺寸 0.6（对象空间），`invS=1/3`，`scaleMin=3` → **世界空间半尺寸 1.8**，顶面 y=1.3。
- box0/box1 重叠区 x∈[1.2,1.8]；box1/box3 重叠区 x∈[4.2,4.8]；box0/box2 重叠区 z∈[1.2,1.8]。
- `boundRadius = max(size)*1.2 = 3.6`（对象数组 o[9]）。
- 每对象 16 float：o[0]=type, o[1..3]=pos, o[4..6]=size, o[7]=color(bitcast), o[8]=0, o[9]=boundRadius, o[10..11]=cos/sin rot, o[12..14]=1/size, o[15]=min(size)。

### 3. 渲染路径（capture 用的是 `sd_render` 一体化 kernel）
`OpenCLBackend.cpp` 中 `KERNEL_SD_RENDER`（:357-426）：
- 步进 48 步，tmin=0.1，tmax=maxDist，命中判据 d<0.002，`t+=max(d,0.01)`。
- `sdSceneMultiImpl`（:160-184）：带 **bound 剔除** `br=boundRadius+d`，`dx²+dy²+dz²>br²` 则跳过该对象；`dObj=sd_box_p(sp)*scaleMin`；`opSmoothUnion(d,dObj,0.15)`。
- `opSmoothUnion`（:136-148）：**bothneg**，仅当 `d1<0 && d2<0` 才做 fillet `d1*h+d2*(1-h)-k*h*(1-h)`，否则 `min(d1,d2)`。
- 法线 `sdSceneNormal`（:318-332）：对 **union 场景** 用中心差分 h=0.003（双边公式 n0-n1-n2+n3 等），含 bound 剔除。
- 光照 `sdLightPixel`（:279-301）：`diff=max(0,n·ld)`，`lighting=0.25+diff*0.95*shadow`，`spec=pow4(max(0,n·h))*0.35`，`rim=(1-max(0,n·v))²*0.25`，`color`=按**对象中心欧氏距离最近者**的 o[7]。
- **阴影** `sdSceneShadow`（:333-345）：从 `p+n*0.02` 沿 ld=(0.577,0.577,0.577) 步进 12 次，mint=0.02, maxt=8, k=8，`d<0.001` 归 0。
- **AO** `sdSceneAO`（:346-356）：4 次采样 `h=0.01+0.12i`，`occ+=(h-d)*sca`，`ao=1-clamp(3*occ,0,1)`。
- 颜色取最近中心对象色，o[7] 为 uint bitcast。

### 4. 构建状态
- **修复后**：x3d.exe 重建 2026/8/8 12:10:04，xraphics.lib 12:09:40（最近对象法线内核），构建日志 `build\build_seam_fix.log`（EXITCODE=0）。旧 lib 备份 `test\internal\xraphics.lib.bak_pre_seamfix`。
- 历史：修复前 x3d.exe 2026/8/3 18:29（bothneg + 修正法线 + lighting 0.25 构建），当时暗线仍在 → bothneg 修正未消除暗线，根因在 union 场法线。

### 5. 模型重建结果（关键矛盾）
- C# 模型 `X3DRender.cs`（SceneD 与 shader 逐条一致：bound 剔除、bothneg、union 法线、AO、shadow、spec、rim）渲染 `model_full.bmp`（784×561）。
- 但模型 **只在极少数像素** 出现 luma<45：
  - 行 409-449 有零星像素：col 457/459/…/487（对应 capture 暗线 A 附近）及 col 612/619/…/698（暗线 B 附近），每行 1 个点，稀疏。
  - 行 460-465 左侧 col 239-244（暗块区，边缘阴影）。
- capture 暗线：行 404-447 col 457→487（线 A），行 401-447 col 612→698（线 B），**连续成线、luma ≈25-44**。
- 对比样例（client 行 430）：模型与 capture 顶面色差很小（mod(68,81,95) vs cap(66,80,93)），但 capture 有连续暗线而模型只有离散暗点 → **模型未能重现连续暗线**。
- 天空拟合：模型 sky 与 capture 完全一致（行 430 等已验证）。

### 6. 暗线世界坐标反投影（正确投影 client=cap-8/cap-39，y=1.3 平面）
- 线 A：world x ≈ 1.317→1.261（z -2.28→0.99）→ 靠近 box0/box1 重叠边 x=1.2，但不恒定。
- 线 B：world x ≈ 4.621→4.439（z -2.61→1.45）→ 靠近 box1/box3 重叠边 x=4.2，但不恒定。
- 反推“x 恰为 1.2/4.2 的 y 平面”：y=1.45(z=-1.7) → y=1.38(z=1.3)，不恒定 → 不是 lens 边在单一高度的投影。
- 旧结论（已作废）：之前用 viewH=6.69、border=(8,10) 做的一切反投影/扫描/拟合全部**无效**，需用 (8,39)+6.383 重做。

### 7. 已排除/仍存疑的假设
- 均匀 0.8× 场景缩放：排除（sfit.ps1）。
- border 偏移扫描：排除（bord.ps1）。
- 窗口尺寸 800×600 假设：已更正为 client 784×561。
- FSR1 上采样：renderScale 未知；若 renderScale<1，internal=w×rs，输出经 FSR。天空拟合无法区分（viewH 与 rs 无关），但暗线**像素宽度/锐度**暗示可能是内部低分辨率 + FSR 的结果（未验证）。
- 命中对象颜色错选：4 个 box 同色 #223344，非原因。
- 法线对象选择（objIdx 单原始体 vs union）：`sd_render` 用的是 union，模型已一致。

## 遗留疑点（下一步建议，但用户要求暂停修复）
> 注：疑点 2/3 已随根因确认（union 场法线偏斜 + AO 探入缝内）及最近对象法线修复而化解。FSR/renderScale 疑点（疑点 1）仍未实测，与暗线无因果（连续线由 AO 所致），仅影响是否“放大像素”，可后续核查。
1. **renderScale 实际值**（配置里 renderScale_？FSR 是否启用）→ 决定内部分辨率是否 627×449。
2. ~~模型在暗线位置的单点暗像素与 capture 连续线的关系~~ → 已确认：AO 沿斜法线探入重叠缝，暗像素实际是 AO 阴影；最近对象法线修复后消除。
3. ~~sdSceneMultiImpl 的 bound 剔除在重叠区边缘是否造成场缺口~~ → 排除：暗点由 AO 所致，非场缺口。

## 关键文件
- `src/runtime/xraphics/renderer/opencl/OpenCLBackend.cpp`：kernel `KERNEL_SD_PRIMITIVE`（`sd_render` 命中分支 :434-443、`sdNearestObj` :357、`sdObjNormal` :383、原 `sdSceneNormal` :318、`sdSceneAO` :346、`sdLightPixel` :279、`opSmoothUnion` :136、`sdSceneMultiImpl` :160）、host CPU reference（`sdObjEval`/`sdSceneMultiRef` :1621+、`fill_pixels` :1790-1859）、build opts `-cl-fast-relaxed-math` :1948、`OPENCL_LOG` :13。
- `src/runtime/xraphics/renderer/opencl/kernels/sd_sphere.cl`：单原始体分发（未含 union，主路径未用）。
- `C:\Users\ADMINI~1\AppData\Local\Temp\opencode\`：`fix_test.ps1`（模型修复验证 17→0）、`capture_x3d.ps1`、`scan_dark.ps1`（暗点统计）、`x3d_fresh.png`（修复后捕获）、`x3d_old_buggy.png`（修复前备份）、`x3d_selftest_out.log`（OpenCL 自检全 PASS）、`bench74\`（§7.4 六基准 exe/png/log）、`run_74_benchmarks.ps1`、`X3DRender.cs`/`model_full.bmp`（旧重建）、`trj.ps1`/`wx.ps1`/`bord.ps1` 等（**旧投影，已作废**）。
- `test\x3d.xf`、`test\x3d.exe.asm`：场景定义。
