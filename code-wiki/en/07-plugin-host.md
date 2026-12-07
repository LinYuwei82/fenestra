# 07 Plugins and Plugin Host

> Two extension mechanisms: **in-process dynamic-library plugins** (`include/fns/kernel/plugin.h`, stable C ABI) and a **separate-process plugin host** (executable `fns_plugin_host` under `src/host/` + parent-process management in `src/kernel/plugin_host*.cpp`, interface `plugin_host.h`, protocol `plugin_protocol.h`). Design doc: `docs/plugin-host.md`.

## 1. In-process plugins (C ABI contract)

`include/fns/kernel/plugin.h`:

- `FNS_PLUGIN_EXPORT` export macro (:12-16).
- `kPluginAbiVersion = 1` (:20); the host callback table `PluginHost` is a **pure C struct** to avoid cross-module C++ ABI dependencies (:22-29).
- Entry signature `PluginEntry = int(*)(uint32_t abi_version, const PluginHost*)`; **an ABI mismatch must refuse to load** (:31-32).
- `Plugin::open/attach/detach` (:59-65); destructor discipline (comment at :48): **take commands out before unloading the library**, avoiding dangling calls.
- Supporting domains: `plugin_manifest.h` (manifests), `plugin_signature.h` (Ed25519 verification, `signature_policy = "require" | "allow-unsigned"`, config.h:94-105), `plugin_install.h` (install/rollback).

## 2. Host protocol (`include/fns/kernel/plugin_protocol.h:16-81`)

- `kPluginHostProtocolVersion = 3` (:16); the frame layer **reuses the FNS1 frame protocol** (`fns::ipc::FrameType`, library `fns_ipc`) but over **stdio pipes/socketpair as raw binary** (no Base64, see [03 §6.2](03-ipc-protocol.md)).
- Method names: `host.hello / host.ready / host.load / host.reload / host.install / host.ping`.
- `PluginHostHello{protocol, abi, pid}`; `PluginHostLoadRequest{command_timeout_ms=30000, serial, signature_policy, public_key, plugin}`, wire format `v3\0timeout\0serial\0policy\0public_key\0path` (version-prefix compatible decoding).
- `PluginCommandInfo` line format `name\tcapability\n`; `PluginHostLoadResult{name, version, abi, commands}`; `PluginHostInstallRequest{load, source}`.

Timeout/threading models share the same name across three layers: cmdgen annotation default 30000ms → table row `ExecOn` → host `command_timeout_ms=30000` → parent side adds a 1s buffer (`plugin_host_internal.h:242-255`).

## 3. Host-process side (`src/host/`, target `fns_plugin_host`: `CMakeLists.txt:697-707`)

### 3.1 Entry and self-constraints (`plugin_host_main.cpp:45-186`)

Arguments: `--fns-plugin-host` (required), `--log=`, `--heartbeat-ms=`, `--memory-mb=`, `--cpu-seconds=`; POSIX `setrlimit(RLIMIT_AS/RLIMIT_CPU)` self-constraining (:129-148), Windows `SetErrorMode` + `_set_abort_behavior` (:151-155); transport is stdio (:166, pipes created by the parent).

### 3.2 Server skeleton (`plugin_host_server.{h,cpp}`)

- `PluginHostServer(HostTransport&, heartbeat_ms)` (`plugin_host_server.h:14-43`); handlers: hello/invoke/load/reload/install; built-in `CommandExecutor executor_{2}` (two workers); `ready_` gate.
- Frame loop: a `Writer` mutex serializes writes (`.cpp:50-64`); on startup immediately sends `Hello host.hello` (payload `{protocol,abi,pid}`, :74-77); a `std::jthread` heartbeat periodically sends `Event host.ping` (:80-97); 64 KiB read loop + `FrameReader` incremental framing (:99-120); shutdown stops the executor before unloading the plugin (:126-128).
- `handle`: `Cancel` frame → `executor_.cancel(id)` (:132-148).
- Handshake `handle_hello` (:150-162): requires a received `host.ready` and matching protocol, otherwise `protocol_mismatch`.
- `handle_invoke` (:164-201): control methods routed to `host.load/reload/install`; ordinary commands need `ready_` and a registry hit; `interactive` commands get their timeout set to 0 (:189).
- `handle_reload` (:233-268): first `prepare_plugin_slot` for a new slot → `wait_idle(kReloadDrainTimeoutMs=5000)` → **destroy the old plugin before destroying the old registry**.
- `handle_install` (:271-341): target-equivalence check → drain → unload → `install_plugin` → on failure `restore_old` rollback → on success `finalize_plugin_install`.
- `send_outcome` (:343-362): `CommandState` → Response/Error frames, the `"cancelled"/"timed_out"` semantic strings consistent with the main process.

### 3.3 Slot — where dlopen actually happens (`plugin_host_slot.cpp:24-94`)

**Signature verification happens before dlopen** (:29-37); manifest load + `check_plugin_compatibility(kPluginAbiVersion, host version)` (:42-62); without a manifest, a conservative fallback (:63-67); `Plugin::open` attaches to the host-private `CommandRegistry` (:69-92); returns the command list `{name, capability}`.

## 4. Parent-process side (`include/fns/kernel/plugin_host.h` + `src/kernel/plugin_host*.cpp`)

### 4.1 Public API (`plugin_host.h:19-125`)

- `PluginHostOptions{executable, plugin, attach, startup_timeout=5000ms, max_restarts=1, signature, limits(PluginHostLimits), log_path, heartbeat_interval=5000ms}`.
- `PluginHostProcess`: `launch/attach/detach/reload/install_update/alive/healthy/degraded/restart_count/kill/commands/plugin_name/version/abi`. One instance = one host process + one plugin.
- Lifecycle comments (:49-53): **when the host crashes, pending and subsequent proxy calls all return `Status::Failed`, the main process is unaffected**; heartbeat missing for over 3 periods counts as unhealthy (:40-41); resource limits via Windows Job Object / POSIX self rlimit (:17-22).

### 4.2 Connection and invocation (`plugin_host_internal.h`)

- `Impl::connect` (:85-171): spawn → wait for hello → protocol/ABI check → send `host.ready` → send `host.load`.
- `shutdown` (:178-193): `close_write` → wait 2000ms → terminate → join reader → `fail_pending` (graceful exit first).
- `request` (:208-240): id allocation, timeout clears pending and **sends a Cancel frame**; `invoke` waits `command_timeout_ms + 1000`.
- `healthy` (:270-282): active within 3 heartbeat periods; `read_loop/dispatch/handle_disconnect/fail_pending` (:284-365).
- Lenient error parsing: `error_from_host_payload` (:40-62) supports both the `{"code","detail"}` envelope and legacy bare codes, unknown text is kept as `detail`.

### 4.3 Crash rebuild and command proxying

- `Handle::acquire` (:393-415): notices child death and restarts on demand; exceeding `max_restarts` enters `degraded`; `note_success` (:417-420) resets the consecutive-restart counter.
- Command-panel proxying (`plugin_host.cpp:21-99`): `make_proxy_descriptor` generates an `ExecOn::Worker` descriptor for each host command (timeout/serial taken from the attach options), handler = `handle->acquire()` → `impl->invoke(name,payload)` → `note_success()`; `attach` rolls back on same-name conflicts; `detach` removes them. In short: **host commands appear as ordinary worker commands in the main process registry**, invisible to the frontend.

## 5. Tests and evidence

Contract tests: `tests/plugin_test.cpp`, `plugin_host_test.cpp`, `plugin_host_reload_test.cpp`, `plugin_host_restart_test.cpp`, `plugin_install_test.cpp`, `plugin_manifest_test.cpp`, `plugin_signature_test.cpp`; fixture dynamic libraries: `plugin_sample.cpp`, `plugin_crash.cpp`, `plugin_crash_once.cpp` (crash-rebuild criterion), `plugin_bad_capability.cpp`, `plugin_reload.cpp`. Real-machine evidence archived under `docs/evidence/` (e.g. `fns22-20261205`).
