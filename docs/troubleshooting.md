# 故障排查

<a id="windows-file-drop-noop"></a>
## Windows 文件拖放：拖进来毫无反应

**关键词**：Windows 文件拖放 / 拖放无反应 / 红色禁止光标 / 禁止符号 / `DragEnter` 后立刻 `DragLeave` / 收不到 `Drop` / `DROPEFFECT_NONE` / WebView2 `IDropTarget` / `AllowExternalDrop`

### 症状

- Windows 上启用 `Runtime::set_file_drop_handler` 后，文件拖入窗口不触发任何回调，页面也收不到 `file_drop` 消息。
- 指针进入正文区时显示红色禁止光标（禁止符号）。
- 拖放目标先收到 `DragEnter`，紧接着收到 `DragLeave`，始终收不到 `Drop`。
- 用户侧描述通常只有一句：「把文件拖进来毫无反应」。

### 日志特征

在 `IDropTarget` 实现里打点后，典型序列为：

```text
DragEnter(QueryGetData=S_OK, effect=COPY) → DragLeave → 无 Drop
```

`QueryGetData` 返回 `S_OK` 说明数据本身是合法的 `CF_HDROP`，问题不在路径格式，而在**拖放事件被另一个目标接走**。

### 影响范围

- 仅 Windows（WebView2）路径；macOS 的 WKWebView 与 Linux 的 WebKitGTK 不走这套渲染子窗口逻辑。
- **mdpad 和 mote 两个狗粮应用都撞过同一个问题**，症状都是「拖进来毫无反应」。

### 根因

`ICoreWebView2Controller4::AllowExternalDrop(FALSE)` 只能阻止 Chromium **新建**拖放目标，拦不住它已经注册在渲染子窗口上的目标。

如果只在控制器父窗口注册自己的 `IDropTarget`：

1. 指针进入正文区后，实际落在 `Chrome_RenderWidgetHostHWND`（或其上级 Widget 窗口）；
2. 该窗口上 Chromium 已注册的拖放目标先接管；
3. 它不接受文件拖放时返回 `DROPEFFECT_NONE`；
4. 宿主看到的就是 `DragEnter` → `DragLeave`、红色禁止光标、永远等不到 `Drop`。

### 修法

框架的最终实现见 `src/platform/windows/win32_webview_drop.cpp`：

1. 先把 `AllowExternalDrop` 设为 `FALSE`；
2. 按「离指针最近」优先注册窗口：`Chrome_RenderWidgetHostHWND` → `Chrome_WidgetWin_1` → `Chrome_WidgetWin_0` → 控制器父窗口；
3. 子窗口返回 `DRAGDROP_E_ALREADYREGISTERED` 时，先 `RevokeDragDrop` 撤销 Chromium 已注册的目标，再注册自己的；
4. 某个窗口注册失败（例如跨进程窗口）就继续向上一层回退，第一个成功即停止；
5. 只接受 `CF_HDROP`，`Drop` 时用 `DragQueryFileW` 取出真实路径；
6. `set_file_drop_handler({})`、析构与 WebView 销毁路径撤销**实际注册成功的那个窗口**，不会留下悬空 target。

修复后：`DragEnter` / `DragOver` 返回 `DROPEFFECT_COPY`，`Drop` 触发 C++ 回调并拿到真实绝对路径。

### 验证

- 拖入单个或多个文件，`FileDropCallback` 收到对应路径列表；
- 页面收到 `{"type":"file_drop","paths":[...]}`；
- 拖入纯文本或图片时无回调（只接受文件），光标不再是禁止态。

### 预防

- 使用 `Runtime::set_file_drop_handler` 即可，不需要也不应该自己再向父窗口注册 `IDropTarget`。
- 启用后不要调用 `set_file_drop_enabled(true)`，否则 `AllowExternalDrop` 被改回 `TRUE`，WebView2 会重新抢走拖放。
- 接受「页面内 HTML5 拖放（文本/图片拖入、`dragover` 高亮）不可用」的代价；需要页面内拖放时不要启用原生文件拖放接管。

相关：[上手教程 · Windows 文件拖放](getting-started.md#windows-file-drop) · [API 参考 · Windows 拖放接管细节](api.md)
