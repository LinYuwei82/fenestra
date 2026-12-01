# WebView2 SDK（vendored）

- 版本：`1.0.4370.26`
- 来源：NuGet `Microsoft.Web.WebView2`（https://www.nuget.org/packages/Microsoft.Web.WebView2）
- 仅保留 x64 运行所需的最小文件：
  - `include/WebView2.h`、`include/WebView2EnvironmentOptions.h`
  - `lib/x64/WebView2Loader.dll.lib`（导入库）
  - `bin/x64/WebView2Loader.dll`（构建后复制到可执行文件目录）
- 许可：见 `LICENSE.txt` 与 `NOTICE.txt`（Microsoft，BSD-3-Clause 风格）。
- 说明：第三方 vendored 头文件体积较大，豁免单文件 500 行约定。
