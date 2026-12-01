#include "templates.h"

#include <string>
#include <string_view>
#include <vector>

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
  <p id="status">运行中</p>
  <script src="app.js"></script>
</body>
</html>
)HTML";

constexpr std::string_view kPlainScript = R"JS(document.getElementById("status").textContent =
  "Fenestra 已加载 " + document.title;
)JS";

constexpr std::string_view kPlainStyle =
    R"CSS(body { font-family: system-ui, sans-serif; margin: 3rem; }
h1 { font-size: 2rem; }
)CSS";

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

constexpr std::string_view kVueMain = R"JS(import { createApp } from "vue";
import App from "./App.vue";

createApp(App).mount("#app");
)JS";

constexpr std::string_view kVueApp = R"VUE(<script setup>
import { ref } from "vue";

const message = ref("Fenestra + Vue");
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

constexpr std::string_view kReactMain = R"JS(import React from "react";
import { createRoot } from "react-dom/client";
import App from "./App.jsx";

createRoot(document.getElementById("root")).render(<App />);
)JS";

constexpr std::string_view kReactApp = R"JSX(import React from "react";
import "./app.css";

export default function App() {
  return (
    <main>
      <h1>@NAME@</h1>
      <p>Fenestra + React</p>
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
    {"app.js", kPlainScript},
    {"app.css", kPlainStyle},
};

const std::vector<TemplateFile> kVueFiles = {
    {"index.html", kVueIndex}, {"package.json", kVuePackage}, {"vite.config.js", kViteVueConfig},
    {"src/main.js", kVueMain}, {"src/App.vue", kVueApp},
};

const std::vector<TemplateFile> kReactFiles = {
    {"index.html", kReactIndex},          {"package.json", kReactPackage},
    {"vite.config.js", kViteReactConfig}, {"src/main.jsx", kReactMain},
    {"src/App.jsx", kReactApp},           {"src/app.css", kReactStyle},
};

}  // namespace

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

namespace {

constexpr std::string_view kProjectMainTemplate = R"CPP(#include <memory>
#include <utility>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

                                                        namespace fns::gen {
                                                        std::unique_ptr<::fns::kernel::AssetProvider> make_embedded_assets();
                                                        }

                                                        int main() {
                                                            fns::kernel::RuntimeConfig config;
                                                            config.window.title = "@NAME@";
                                                            config.asset_provider = fns::gen::make_embedded_assets();
                                                            config.start_url =
                                                                "app://localhost/"
                                                                "index.html";

#if defined(_WIN32)
                                                            auto platform = fns::kernel::make_win32_platform();
#elif defined(__APPLE__)
                                                            auto platform = fns::kernel::make_cocoa_platform();
#else
                                                            auto platform = fns::kernel::make_x11_platform();
#endif

                                                            fns::kernel::Runtime runtime(config, std::move(platform));
                                                            if (!runtime.initialize()) {
                                                                return 1;
                                                            }
                                                            return runtime.run();
                                                        }
)CPP";

constexpr std::string_view kProjectCMakeTemplate = R"CMAKE(cmake_minimum_required(VERSION 3.28)
project(@NAME@ LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

# FENESTRA_ROOT 指向 Fenestra 仓库根目录（CMake 变量或环境变量）。
if(NOT FENESTRA_ROOT)
    set(FENESTRA_ROOT "$ENV{FENESTRA_ROOT}")
endif()
if(NOT FENESTRA_ROOT)
    message(FATAL_ERROR "请设置 FENESTRA_ROOT 指向 Fenestra 仓库")
endif()

add_subdirectory(${FENESTRA_ROOT} fenestra)

add_executable(@NAME@ src/main.cpp generated/assets.gen.cpp)
target_link_libraries(@NAME@ PRIVATE fns_kernel fns_platform)
)CMAKE";

}  // namespace

bool scaffold_project(const std::string& app_name, const std::filesystem::path& dir,
                      std::string& error) {
    const std::string main_cpp = detail::replace_all(kProjectMainTemplate, "@NAME@", app_name);
    const std::string cmake = detail::replace_all(kProjectCMakeTemplate, "@NAME@", app_name);
    if (!detail::write_text(dir / "CMakeLists.txt", cmake) ||
        !detail::write_text(dir / "src" / "main.cpp", main_cpp)) {
        error = "cannot scaffold " + dir.string();
        return false;
    }
    return true;
}

}  // namespace fns::cli
