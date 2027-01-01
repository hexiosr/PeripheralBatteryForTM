# UI 实现笔记与踩坑记录

本文记录 `PluginOptions.cpp` 自绘设置对话框里容易复发的界面问题、根因和修法，方便后续改皮肤时避坑。

## 输入框四角出现小尖角（胶囊圆角被“咬”出直角）

**现象**：胶囊形输入框（尤其是聚焦出现 2px 蓝色边框时），圆角外侧四个角各冒出一个小小的白色/底色尖角，或者蓝色圆角描边在四角出现缺口，看起来像“四角尖尖”。

**根因**：
- 输入框由两部分叠出来：父窗口在 `WM_PAINT` 里用 GDI+ 画胶囊底、圆角和聚焦描边（`DrawFieldBox`，位于 `PluginOptions.cpp`）；上面再盖一个原生 `EDIT` 子窗口负责文字、选区和光标，背景由 `WM_CTLCOLOREDIT` 返回的实色画刷（`FieldBgBrush`）填充。
- 原生 `EDIT` 的窗口区域和背景画刷永远是**直角矩形**，不会跟随父窗口的圆角裁剪。
- `ComputeLayoutPass` 里 `L.field_inset = S(5)` 只是把 `EDIT` 矩形四边内缩，但胶囊半径约为 `field_h / 2`；在圆角弧线附近，内缩后的直角顶点离圆弧边界只剩约 0.1 个逻辑像素的余量。再加上 `mkEdit` 为了修正文字垂直位置把窗口上移 `S(1)`（顶部实际只内缩 `S(4)`）、`S()` 取整以及 2px 聚焦描边本身占的宽度，这个直角必然压到父窗口已经画好的圆角描边上。
- 结果就是 `EDIT` 用不透明的输入框底色盖掉了圆弧那一小块，露出矩形的直角。未聚焦的细描边时不明显，一聚焦变成 2px 主色描边就非常显眼。总览图里那个输入框（如数字 `1`）四角的缺口就是这个原因，与 GDI+ 抗锯齿或圆角半径写错无关。

**解决方法**：
- 在创建输入框的 `mkEdit` 里，给 `EDIT` 子窗口设置一个圆角窗口 region（`SetWindowRgn`）：先按字段胶囊轮廓内缩 `S(3)` 生成 `CreateRoundRectRgn`，再与 `EDIT` 自身客户区矩形 `RGN_AND` 求交，把四个直角从窗口区域上真正裁掉；`SetWindowRgn` 成功后 region 由系统接管，失败才释放。
- 这样 `EDIT` 的背景画刷和文字绘制都被限制在胶囊圆弧以内，无法再覆盖父窗口的圆角描边和聚焦蓝边；同时保留原有 `field_inset` 和文字垂直微调，不改变输入框尺寸与行高，也不影响居中文字、选区和光标。
- 注意 `CreateRoundRectRgn` 的坐标必须是**相对 EDIT 子窗口自身左上角**的客户区坐标（`EDIT` 左边缘在对话框 `x`，上边缘在 `text_y`），不能直接传父对话框坐标，否则 region 会落在窗口外、与客户区求交后为空，表现为输入框里文字和光标全部消失。
- 后续若再调整圆角半径、边框粗细或 `mkEdit` 的垂直偏移，不需要重新凑 `field_inset` 的数值，只要保证 region 的 `S(3)` 内缩不小于描边外扩宽度，并保持坐标相对 EDIT 自身换算即可。

**相关位置**：`src/plugin/PluginOptions.cpp`
- `ComputeLayoutPass()`：`L.field_inset`、`L.field_h`
- `DrawFieldBox()`：胶囊底、聚焦外发光、描边
- `ShowOptionsDialog()` 内 `mkEdit` lambda：创建 `EDIT` 并设置圆角窗口 region
- `WM_CTLCOLOREDIT` / `FieldBgBrush()`：`EDIT` 的实色背景画刷

## 双行任务栏下电量圆环跑到上一行（D2D 直写 DIB 行序错误）

**现象**：TrafficMonitor 开启 D2D 且任务栏使用双行布局时，PeripheralBattery 的 K5/G87 电量圆环出现在上一行位置，底行只剩文字。

**根因**：
- 双行任务栏下半格的条目实际绘制在 48px 高物理 DIB 的 `y=24..48`（宿主传入的条目坐标也是 `y=24`，DC 映射为 `MM_TEXT` 且 viewport/window origin 均为 0）。
- 为保留 D2D 抗锯齿边缘，`DrawGdiplusLayer` 会把 GDI+ 渲染结果反预乘后直接写入宿主 DIB 的 `bmBits`。
- D2D 互操作目标实际按**自顶向下**行序读取 `bmBits`，但 `GetObjectW` 返回的 `DIBSECTION.dsBmih.biHeight` 是正数 `+48`。旧代码按常规 bottom-up DIB 做 `th - 1 - y` 翻转，结果把下半格的圆环镜像到了上半格。

**解决方法**：
- 在 D2D 互操作 DIB 的直写分支中不要再按 `biHeight > 0` 翻转行号，直接按屏幕自上而下的 `t + row` 写 `bmBits`。
- 可用 `LPtoDP` 把逻辑坐标变换到设备坐标，兼容 DC 映射（当前宿主为恒等映射）。AlphaBlend 回退路径仍由 GDI 自己处理坐标与行序，不受此问题影响。

**相关位置**：`src/plugin/BatteryDraw.cpp` `DrawGdiplusLayer()`
