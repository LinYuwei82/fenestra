#include "templates_extra.h"

#include <string>
#include <string_view>
#include <vector>

#include "fns/frontend/ipc_client.h"
#include "templates_common.h"

namespace fns::cli::detail {
namespace {

// vanilla-ts
constexpr std::string_view kVanillaIndex = R"HTML(<!doctype html>
<html>
<head>
  <meta charset="utf-8">
  <title>@NAME@</title>
</head>
<body>
  <main>
    <h1>@NAME@</h1>
    <p id="status">calling C++ ...</p>
  </main>
  <script type="module" src="/src/main.ts"></script>
</body>
</html>
)HTML";

constexpr std::string_view kVanillaPackage = R"JSON({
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
    "@fenestra-js/client": "@FNS_CLIENT_VERSION@"
  },
  "devDependencies": {
    "typescript": "^5.7.2",
    "vite": "^6.0.7"
  }
}
)JSON";

constexpr std::string_view kVanillaTsConfig = R"JSON({
  "compilerOptions": {
    "target": "ES2022",
    "module": "ESNext",
    "moduleResolution": "Bundler",
    "strict": true,
    "noEmit": true,
    "skipLibCheck": true,
    "lib": ["ES2022", "DOM", "DOM.Iterable"],
    "types": ["vite/client"]
  },
  "include": ["src"]
}
)JSON";

constexpr std::string_view kVanillaMain = R"TS(import "./fns-ipc.js";

const status = document.getElementById("status");

// 调用一个 C++ 命令（见 src/commands.cpp 的 greet）。
window.__fns
  .invoke<string>("greet", { name: document.title })
  .then((reply) => {
    if (status !== null) {
      status.textContent = reply;
    }
  })
  .catch((err: Error) => {
    if (status !== null) {
      status.textContent = "invoke failed: " + err.message;
    }
  });

// 订阅内核事件（C++ 侧经 EventBus 发布主题）。
window.__fns.onEvent((topic, payload) => {
  console.log("[fns]", topic, payload);
});
)TS";

constexpr std::string_view kVanillaStyle =
    R"CSS(body { font-family: system-ui, sans-serif; margin: 3rem; }
h1 { font-size: 2rem; }
)CSS";
// vue-ts
constexpr std::string_view kVueTsIndex = R"HTML(<!doctype html>
<html>
<head>
  <meta charset="utf-8">
  <title>@NAME@</title>
</head>
<body>
  <div id="app"></div>
  <script type="module" src="/src/main.ts"></script>
</body>
</html>
)HTML";

constexpr std::string_view kVueTsPackage = R"JSON({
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
    "typescript": "^5.7.2",
    "vite": "^6.0.7"
  }
}
)JSON";

constexpr std::string_view kVueTsConfig = R"JSON({
  "compilerOptions": {
    "target": "ES2022",
    "module": "ESNext",
    "moduleResolution": "Bundler",
    "strict": true,
    "noEmit": true,
    "skipLibCheck": true,
    "jsx": "preserve",
    "lib": ["ES2022", "DOM", "DOM.Iterable"],
    "types": ["vite/client"]
  },
  "include": ["src/**/*.ts", "src/**/*.d.ts", "src/**/*.vue"]
}
)JSON";
constexpr std::string_view kVueTsShims = R"TS(/// <reference types="vite/client" />

declare module "*.vue" {
  import type { DefineComponent } from "vue";
  const component: DefineComponent<{}, {}, any>;
  export default component;
}
)TS";

constexpr std::string_view kVueTsMain = R"TS(import "./fns-ipc.js";
import { createApp } from "vue";
import App from "./App.vue";

createApp(App).mount("#app");
)TS";

constexpr std::string_view kVueTsApp = R"VUE(<script setup lang="ts">
import { onMounted, ref } from "vue";

const message = ref<string>("calling C++ ...");

// 调用一个 C++ 命令（见 src/commands.cpp 的 greet）。
onMounted(async () => {
  try {
    message.value = await window.__fns.invoke<string>("greet", { name: "Vue + TS" });
  } catch (err) {
    message.value = "invoke failed: " + (err as Error).message;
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
// react-ts
constexpr std::string_view kReactTsIndex = R"HTML(<!doctype html>
<html>
<head>
  <meta charset="utf-8">
  <title>@NAME@</title>
</head>
<body>
  <div id="root"></div>
  <script type="module" src="/src/main.tsx"></script>
</body>
</html>
)HTML";

constexpr std::string_view kReactTsPackage = R"JSON({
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
    "@types/react": "^19.0.2",
    "@types/react-dom": "^19.0.2",
    "@vitejs/plugin-react": "^4.3.4",
    "typescript": "^5.7.2",
    "vite": "^6.0.7"
  }
}
)JSON";

constexpr std::string_view kReactTsConfig = R"JSON({
  "compilerOptions": {
    "target": "ES2022",
    "module": "ESNext",
    "moduleResolution": "Bundler",
    "jsx": "react-jsx",
    "strict": true,
    "noEmit": true,
    "skipLibCheck": true,
    "lib": ["ES2022", "DOM", "DOM.Iterable"],
    "types": ["vite/client"]
  },
  "include": ["src"]
}
)JSON";

constexpr std::string_view kReactTsMain = R"TSX(import "./fns-ipc.js";
import { createRoot } from "react-dom/client";
import App from "./App";
import "./app.css";

const root = document.getElementById("root");
if (root !== null) {
  createRoot(root).render(<App />);
}
)TSX";

constexpr std::string_view kReactTsApp = R"TSX(import { useEffect, useState } from "react";
import "./app.css";

export default function App() {
  const [message, setMessage] = useState("calling C++ ...");

  // 调用一个 C++ 命令（见 src/commands.cpp 的 greet）。
  useEffect(() => {
    window.__fns
      .invoke<string>("greet", { name: "React + TS" })
      .then(setMessage)
      .catch((err: Error) => setMessage("invoke failed: " + err.message));
  }, []);

  return (
    <main>
      <h1>@NAME@</h1>
      <p>{message}</p>
    </main>
  );
}
)TSX";

constexpr std::string_view kReactTsStyle =
    R"CSS(main { font-family: system-ui, sans-serif; margin: 3rem; }
h1 { font-size: 2rem; }
)CSS";
// svelte
constexpr std::string_view kSvelteIndex = R"HTML(<!doctype html>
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

constexpr std::string_view kSveltePackage = R"JSON({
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
    "@fenestra-js/client": "@FNS_CLIENT_VERSION@"
  },
  "devDependencies": {
    "@sveltejs/vite-plugin-svelte": "^5.0.3",
    "svelte": "^5.16.0",
    "vite": "^6.0.7"
  }
}
)JSON";

constexpr std::string_view kSvelteMain = R"JS(import "./fns-ipc.js";
import { mount } from "svelte";
import App from "./App.svelte";
import "./app.css";

const target = document.getElementById("app");
export default target === null ? undefined : mount(App, { target });
)JS";

constexpr std::string_view kSvelteApp = R"SVELTE(<script>
  let message = "calling C++ ...";

  // 调用一个 C++ 命令（见 src/commands.cpp 的 greet）。
  window.__fns
    .invoke("greet", { name: "Svelte" })
    .then((reply) => { message = reply; })
    .catch((err) => { message = "invoke failed: " + err.message; });
</script>

<main>
  <h1>@NAME@</h1>
  <p>{message}</p>
</main>

<style>
main { font-family: system-ui, sans-serif; margin: 3rem; }
h1 { font-size: 2rem; }
</style>
)SVELTE";

constexpr std::string_view kSvelteStyle =
    R"CSS(body { margin: 0; }
)CSS";
// solid
constexpr std::string_view kSolidIndex = R"HTML(<!doctype html>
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

constexpr std::string_view kSolidPackage = R"JSON({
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
    "solid-js": "^1.9.3"
  },
  "devDependencies": {
    "vite": "^6.0.7",
    "vite-plugin-solid": "^2.11.0"
  }
}
)JSON";

constexpr std::string_view kSolidMain = R"JSX(import "./fns-ipc.js";
import { render } from "solid-js/web";
import App from "./App.jsx";

render(() => <App />, document.getElementById("root"));
)JSX";

constexpr std::string_view kSolidApp = R"JSX(import { createSignal } from "solid-js";

export default function App() {
  const [message, setMessage] = createSignal("calling C++ ...");

  // 调用一个 C++ 命令（见 src/commands.cpp 的 greet）。
  window.__fns
    .invoke("greet", { name: "Solid" })
    .then(setMessage)
    .catch((err) => setMessage("invoke failed: " + err.message));

  return (
    <main>
      <h1>@NAME@</h1>
      <p>{message()}</p>
    </main>
  );
}
)JSX";

constexpr std::string_view kSolidStyle =
    R"CSS(main { font-family: system-ui, sans-serif; margin: 3rem; }
h1 { font-size: 2rem; }
)CSS";

bool fail_write(std::string_view template_name, const std::filesystem::path& frontend,
                std::string& error) {
    error = "cannot write " + std::string(template_name) + " template into " + frontend.string();
    return false;
}

}  // namespace

bool write_extra_template(std::string_view name, const std::filesystem::path& frontend,
                          const std::string& app_name, std::string& error) {
    if (name == "vanilla-ts") {
        const std::string config = make_vite_config("", "fenestraDevCsp");
        const std::vector<TemplateFile> files = {
            {"index.html", kVanillaIndex},       {"package.json", kVanillaPackage},
            {"tsconfig.json", kVanillaTsConfig}, {"vite.config.js", config},
            {"src/main.ts", kVanillaMain},       {"src/style.css", kVanillaStyle},
            {"src/fns.d.ts", kFnsDts},           {"src/fns-ipc.js", fns::frontend::kIpcClientJs},
        };
        return write_files(files, frontend, app_name) ? true : fail_write(name, frontend, error);
    }
    if (name == "vue-ts") {
        const std::string config =
            make_vite_config(R"(import vue from "@vitejs/plugin-vue";)", "vue(), fenestraDevCsp");
        const std::vector<TemplateFile> files = {
            {"index.html", kVueTsIndex},
            {"package.json", kVueTsPackage},
            {"tsconfig.json", kVueTsConfig},
            {"vite.config.js", config},
            {"src/main.ts", kVueTsMain},
            {"src/App.vue", kVueTsApp},
            {"src/shims-vue.d.ts", kVueTsShims},
            {"src/fns.d.ts", kFnsDts},
            {"src/fns-ipc.js", fns::frontend::kIpcClientJs},
        };
        return write_files(files, frontend, app_name) ? true : fail_write(name, frontend, error);
    }
    if (name == "react-ts") {
        const std::string config = make_vite_config(R"(import react from "@vitejs/plugin-react";)",
                                                    "react(), fenestraDevCsp");
        const std::vector<TemplateFile> files = {
            {"index.html", kReactTsIndex},
            {"package.json", kReactTsPackage},
            {"tsconfig.json", kReactTsConfig},
            {"vite.config.js", config},
            {"src/main.tsx", kReactTsMain},
            {"src/App.tsx", kReactTsApp},
            {"src/app.css", kReactTsStyle},
            {"src/fns.d.ts", kFnsDts},
            {"src/fns-ipc.js", fns::frontend::kIpcClientJs},
        };
        return write_files(files, frontend, app_name) ? true : fail_write(name, frontend, error);
    }
    if (name == "solid") {
        const std::string config = make_vite_config(R"(import solid from "vite-plugin-solid";)",
                                                    "solid(), fenestraDevCsp");
        const std::vector<TemplateFile> files = {
            {"index.html", kSolidIndex},
            {"package.json", kSolidPackage},
            {"vite.config.js", config},
            {"src/main.jsx", kSolidMain},
            {"src/App.jsx", kSolidApp},
            {"src/app.css", kSolidStyle},
            {"src/fns-ipc.js", fns::frontend::kIpcClientJs},
        };
        return write_files(files, frontend, app_name) ? true : fail_write(name, frontend, error);
    }
    if (name == "svelte") {
        const std::string config =
            make_vite_config(R"(import { svelte } from "@sveltejs/vite-plugin-svelte";)",
                             "svelte(), fenestraDevCsp");
        const std::vector<TemplateFile> files = {
            {"index.html", kSvelteIndex},
            {"package.json", kSveltePackage},
            {"vite.config.js", config},
            {"src/main.js", kSvelteMain},
            {"src/App.svelte", kSvelteApp},
            {"src/app.css", kSvelteStyle},
            {"src/fns-ipc.js", fns::frontend::kIpcClientJs},
        };
        return write_files(files, frontend, app_name) ? true : fail_write(name, frontend, error);
    }
    error = "未知模板: " + std::string(name);
    return false;
}

}  // namespace fns::cli::detail
