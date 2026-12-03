#include "templates.h"

#include <string>
#include <string_view>
#include <vector>

#include "fns/frontend/ipc_client.h"
#include "templates_common.h"
#include "templates_extra.h"

namespace fns::cli {
namespace {

namespace fs = std::filesystem;

using detail::TemplateFile;
using detail::write_files;

constexpr std::string_view kPlainIndex = R"HTML(<!doctype html>
<html>
<head>
  <meta charset="utf-8">
  <title>@NAME@</title>
  <link rel="stylesheet" href="app.css">
</head>
<body>
  <h1>@NAME@</h1>
  <p id="status">calling C++ ...</p>
  <script src="fns-ipc.js"></script>
  <script src="app.js"></script>
</body>
</html>
)HTML";

constexpr std::string_view kPlainScript = R"JS(const status = document.getElementById("status");

// 调用一个 C++ 命令（见 src/commands.cpp 的 greet；fns init 已生成注册表与绑定）。
window.__fns
  .invoke("greet", { name: document.title })
  .then((reply) => {
    status.textContent = reply;
  })
  .catch((err) => {
    status.textContent = "invoke failed: " + err.message;
  });

// 订阅内核事件（C++ 侧经 EventBus 发布主题）。
window.__fns.onEvent((topic, payload) => {
  console.log("[fns]", topic, payload);
});
)JS";

constexpr std::string_view kPlainStyle =
    R"CSS(body { font-family: system-ui, sans-serif; margin: 3rem; }
h1 { font-size: 2rem; }
)CSS";

// plain 直接使用 window.__fns，但仍提供合法 package.json，
// 让生成的 bindings.gen.ts 所需依赖与其他模板保持一致。
constexpr std::string_view kPlainPackage = R"JSON({
  "name": "@SLUG@",
  "private": true,
  "version": "0.1.0",
  "dependencies": {
    "@fenestra-js/client": "@FNS_CLIENT_VERSION@"
  }
}
)JSON";

constexpr std::string_view kVueIndex = R"HTML(<!doctype html>
<html>
<head>
  <meta charset="utf-8">
  <title>@NAME@</title>
</head>
<body>
  <div id="app"></div>
  <script type="module" src="/src/main.js"></script>
</body>
</html>
)HTML";

constexpr std::string_view kVuePackage = R"JSON({
  "name": "@SLUG@",
  "private": true,
  "version": "0.1.0",
  "type": "module",
  "scripts": {
    "dev": "vite",
    "build": "vite build",
    "preview": "vite preview"
  },
  "dependencies": {
    "@fenestra-js/client": "@FNS_CLIENT_VERSION@",
    "vue": "^3.5.13"
  },
  "devDependencies": {
    "@vitejs/plugin-vue": "^5.2.1",
    "vite": "^6.0.7"
  }
}
)JSON";

constexpr std::string_view kViteVueConfig = R"JS(import { defineConfig } from "vite";
import vue from "@vitejs/plugin-vue";

// 开发态 CSP：只放宽到回环地址（与内核 kDevLoopbackCsp 保持一致）。
const devCsp = [
  "default-src 'self'",
  "script-src 'self' 'unsafe-inline' http://127.0.0.1:* http://localhost:*",
  "style-src 'self' 'unsafe-inline'",
  "img-src 'self' data:",
  "connect-src 'self' ws://127.0.0.1:* ws://localhost:* http://127.0.0.1:* http://localhost:*",
  "object-src 'none'",
  "base-uri 'none'",
  "frame-ancestors 'none'",
].join("; ");

const fenestraDevCsp = {
  name: "fenestra-dev-csp",
  apply: "serve",
  transformIndexHtml(html) {
    return html.replace(
      "</head>",
      `<meta http-equiv="Content-Security-Policy" content="${devCsp}"></head>`
    );
  },
};

export default defineConfig({
  base: "./",
  // 硬性绑定回环地址：禁止 0.0.0.0 把开发服务器暴露到局域网。
  server: { host: "127.0.0.1", strictPort: true },
  plugins: [vue(), fenestraDevCsp],
  build: { outDir: "dist" },
});
)JS";

constexpr std::string_view kVueMain = R"JS(import "./fns-ipc.js";
import { createApp } from "vue";
import App from "./App.vue";

createApp(App).mount("#app");
)JS";

constexpr std::string_view kVueApp = R"VUE(<script setup>
import { onMounted, ref } from "vue";

const message = ref("calling C++ ...");

// 调用一个 C++ 命令（见 src/commands.cpp 的 greet）。
onMounted(async () => {
  try {
    message.value = await window.__fns.invoke("greet", { name: "Vue" });
  } catch (err) {
    message.value = "invoke failed: " + err.message;
  }
});
</script>

<template>
  <main>
    <h1>@NAME@</h1>
    <p>{{ message }}</p>
  </main>
</template>

<style>
main { font-family: system-ui, sans-serif; margin: 3rem; }
h1 { font-size: 2rem; }
</style>
)VUE";

constexpr std::string_view kReactIndex = R"HTML(<!doctype html>
<html>
<head>
  <meta charset="utf-8">
  <title>@NAME@</title>
</head>
<body>
  <div id="root"></div>
  <script type="module" src="/src/main.jsx"></script>
</body>
</html>
)HTML";

constexpr std::string_view kReactPackage = R"JSON({
  "name": "@SLUG@",
  "private": true,
  "version": "0.1.0",
  "type": "module",
  "scripts": {
    "dev": "vite",
    "build": "vite build",
    "preview": "vite preview"
  },
  "dependencies": {
    "@fenestra-js/client": "@FNS_CLIENT_VERSION@",
    "react": "^19.0.0",
    "react-dom": "^19.0.0"
  },
  "devDependencies": {
    "@vitejs/plugin-react": "^4.3.4",
    "vite": "^6.0.7"
  }
}
)JSON";

constexpr std::string_view kViteReactConfig = R"JS(import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";

// 开发态 CSP：只放宽到回环地址（与内核 kDevLoopbackCsp 保持一致）。
const devCsp = [
  "default-src 'self'",
  "script-src 'self' 'unsafe-inline' http://127.0.0.1:* http://localhost:*",
  "style-src 'self' 'unsafe-inline'",
  "img-src 'self' data:",
  "connect-src 'self' ws://127.0.0.1:* ws://localhost:* http://127.0.0.1:* http://localhost:*",
  "object-src 'none'",
  "base-uri 'none'",
  "frame-ancestors 'none'",
].join("; ");

const fenestraDevCsp = {
  name: "fenestra-dev-csp",
  apply: "serve",
  transformIndexHtml(html) {
    return html.replace(
      "</head>",
      `<meta http-equiv="Content-Security-Policy" content="${devCsp}"></head>`
    );
  },
};

export default defineConfig({
  base: "./",
  // 硬性绑定回环地址：禁止 0.0.0.0 把开发服务器暴露到局域网。
  server: { host: "127.0.0.1", strictPort: true },
  plugins: [react(), fenestraDevCsp],
  build: { outDir: "dist" },
});
)JS";

constexpr std::string_view kReactMain = R"JS(import "./fns-ipc.js";
import React from "react";
import { createRoot } from "react-dom/client";
import App from "./App.jsx";

createRoot(document.getElementById("root")).render(<App />);
)JS";

constexpr std::string_view kReactApp = R"JSX(import React from "react";
import { useEffect, useState } from "react";
import "./app.css";

export default function App() {
  const [message, setMessage] = useState("calling C++ ...");

  // 调用一个 C++ 命令（见 src/commands.cpp 的 greet）。
  useEffect(() => {
    window.__fns
      .invoke("greet", { name: "React" })
      .then(setMessage)
      .catch((err) => setMessage("invoke failed: " + err.message));
  }, []);

  return (
    <main>
      <h1>@NAME@</h1>
      <p>{message}</p>
    </main>
  );
}
)JSX";

constexpr std::string_view kReactStyle =
    R"CSS(main { font-family: system-ui, sans-serif; margin: 3rem; }
h1 { font-size: 2rem; }
)CSS";

const std::vector<TemplateFile> kPlainFiles = {
    {"index.html", kPlainIndex},
    {"package.json", kPlainPackage},
    {"fns-ipc.js", fns::frontend::kIpcClientJs},
    {"app.js", kPlainScript},
    {"app.css", kPlainStyle},
};

const std::vector<TemplateFile> kVueFiles = {
    {"index.html", kVueIndex},
    {"package.json", kVuePackage},
    {"vite.config.js", kViteVueConfig},
    {"src/main.js", kVueMain},
    {"src/fns-ipc.js", fns::frontend::kIpcClientJs},
    {"src/App.vue", kVueApp},
};

const std::vector<TemplateFile> kReactFiles = {
    {"index.html", kReactIndex},
    {"package.json", kReactPackage},
    {"vite.config.js", kViteReactConfig},
    {"src/main.jsx", kReactMain},
    {"src/fns-ipc.js", fns::frontend::kIpcClientJs},
    {"src/App.jsx", kReactApp},
    {"src/app.css", kReactStyle},
};

// 所有内置模板可能写入的文件并集（相对 frontend/）。切换模板时按此清理，
// 避免旧模板独有的文件与新手架并存；不涉及 dist、node_modules 等构建产物。
constexpr std::string_view kTemplateFrontendFiles[] = {
    "index.html",       "fns-ipc.js",        "app.js",       "app.css",
    "package.json",     "vite.config.js",    "tsconfig.json", "src/main.js",
    "src/fns-ipc.js",   "src/App.vue",       "src/App.jsx",  "src/App.tsx",
    "src/App.svelte",   "src/main.jsx",      "src/main.ts",  "src/main.tsx",
    "src/app.css",      "src/style.css",     "src/fns.d.ts", "src/shims-vue.d.ts",
};

}  // namespace

void remove_template_frontend_files(const fs::path& frontend) {
    std::error_code ec;
    for (const std::string_view file : kTemplateFrontendFiles) {
        fs::remove(frontend / fs::path(file), ec);
    }
}

std::string_view template_names() {
    return "plain, vue, react, vanilla-ts, vue-ts, react-ts, svelte, solid";
}
bool is_known_template(std::string_view name) {
    return name == "plain" || name == "vue" || name == "react" || name == "vanilla-ts" ||
           name == "vue-ts" || name == "react-ts" || name == "svelte" || name == "solid";
}

bool write_frontend_template(std::string_view name, const std::filesystem::path& frontend,
                             const std::string& app_name, std::string& error) {
    if (name == "plain") {
        if (!write_files(kPlainFiles, frontend, app_name)) {
            error = "cannot write plain template into " + frontend.string();
            return false;
        }
        return true;
    }
    if (name == "vue") {
        if (!write_files(kVueFiles, frontend, app_name)) {
            error = "cannot write vue template into " + frontend.string();
            return false;
        }
        return true;
    }
    if (name == "react") {
        if (!write_files(kReactFiles, frontend, app_name)) {
            error = "cannot write react template into " + frontend.string();
            return false;
        }
        return true;
    }
    return detail::write_extra_template(name, frontend, app_name, error);
}

}  // namespace fns::cli
