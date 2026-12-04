// WP4 H255 真机轮驱动（fenestra#17 §8，仅测试物料不入正式库）：
// 无 GUI、无 mdpad 依赖，直连 fns_updater 全链 check→download→apply→relaunch。
// 每场景独立 --state（防重放游标互不污染）。成功路径 relaunch 后本进程即被
// ExitProcess 终止，判据看 beacon；失败路径本进程存活并打印错误（不让位）。
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "fns/updater/apply.h"
#include "fns/updater/error.h"
#include "fns/updater/manifest.h"
#include "fns/updater/updater.h"
#include "fns/updater/version.h"

namespace {

using fns::updater::UpdateError;

struct Opts {
    std::string cmd;
    std::string url;
    std::string pub;
    std::string cur = "0.3.1";
    std::string state;
    std::string dl;
    std::string inst;
    std::string instexe;
    std::string pkg;
    std::string beacon;
    std::string expect;  // apply/feed 用；full 用 format(info.version)
};

void emit(const char* event, bool ok, const std::string& detail) {
    std::printf("{\"event\":\"%s\",\"ok\":%s%s}\n", event, ok ? "true" : "false",
                detail.empty() ? "" : ("," + detail).c_str());
    std::fflush(stdout);
}

void emit_err(const char* event, UpdateError e) {
    std::string d = std::string("\"error\":\"") + std::string(to_string(e)) + "\"";
    const auto diag = fns::updater::error_detail(e);
    if (!diag.empty()) {
        d += ",\"diag\":\"" + std::string(diag) + "\"";
    }
    emit(event, false, d);
}

std::string q(const std::string& s) { return "\"" + s + "\""; }

int parse(int argc, char** argv, Opts& o) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: wp4_harness <check|full|apply|feed> [opts]\n");
        return 2;
    }
    o.cmd = argv[1];
    for (int i = 2; i < argc; ++i) {
        std::string k = argv[i];
        auto take = [&](std::string& dst) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing value for %s\n", k.c_str());
                std::exit(2);
            }
            dst = argv[++i];
        };
        if (k == "--url") take(o.url);
        else if (k == "--pub") take(o.pub);
        else if (k == "--cur") take(o.cur);
        else if (k == "--state") take(o.state);
        else if (k == "--dl") take(o.dl);
        else if (k == "--inst") take(o.inst);
        else if (k == "--instexe") take(o.instexe);
        else if (k == "--pkg") take(o.pkg);
        else if (k == "--beacon") take(o.beacon);
        else if (k == "--expect") take(o.expect);
        else {
            std::fprintf(stderr, "unknown opt %s\n", k.c_str());
            return 2;
        }
    }
    return 0;
}

fns::updater::NsisOptions make_options(const Opts& o, const std::string& expected) {
    fns::updater::NsisOptions options;
    options.silent_args = "/S";
    options.installed_path = o.inst;
    options.installed_exe = o.instexe;
    options.expected_version = expected;  // 默认 VerQueryValueW probe（不注入桩）
    return options;
}

}  // namespace

int main(int argc, char** argv) {
    Opts o;
    if (const int rc = parse(argc, argv, o); rc != 0) {
        return rc;
    }
    const auto cur = fns::updater::parse_version(o.cur);
    if (!cur) {
        emit_err("version", cur.error());
        return 2;
    }

    fns::updater::UpdateConfig cfg;
    cfg.manifest_url = o.url;
    cfg.public_key_hex = o.pub;
    cfg.current_version = *cur;
    cfg.state_file = o.state;
    fns::updater::Updater updater(std::move(cfg));

    if (o.cmd == "check") {
        auto info = updater.check_now();
        if (!info) {
            emit_err("check", info.error());
            return 1;
        }
        emit("check", true, "\"version\":" + q(fns::updater::format(info->version)) +
                                ",\"release_seq\":" + std::to_string(info->release_seq) +
                                ",\"url\":" + q(info->url));
        return 0;
    }

    if (o.cmd == "apply" || o.cmd == "feed") {
        const char* event = o.cmd.c_str();
        auto strategy = fns::updater::make_nsis_strategy(make_options(o, o.expect));
        auto r = fns::updater::apply_update(o.pkg, *strategy);
        if (!r) {
            emit_err(event, r.error());
            return 1;
        }
        emit(event, true, "\"installed_path\":" + q(r->string()));
        return 0;
    }

    if (o.cmd == "full") {
        auto info = updater.check_now();
        if (!info) {
            emit_err("check", info.error());
            return 10;
        }
        emit("check", true, "\"version\":" + q(fns::updater::format(info->version)) +
                                ",\"release_seq\":" + std::to_string(info->release_seq));
        auto pkg = updater.download_now(*info, o.dl);
        if (!pkg) {
            emit_err("download", pkg.error());
            return 11;
        }
        emit("download", true, "\"path\":" + q(pkg->string()));
        auto strategy = fns::updater::make_nsis_strategy(
            make_options(o, fns::updater::format(info->version)));
        auto applied = fns::updater::apply_update(*pkg, *strategy);
        if (!applied) {
            // 装后校验不过：旧进程（本 harness）继续存活并明示失败＝判据③形态。
            emit_err("apply", applied.error());
            return 12;
        }
        emit("apply", true, "\"installed_path\":" + q(applied->string()));
        if (o.beacon.empty()) {
            emit("relaunch", true, "\"skipped\":true");
            return 0;
        }
        const std::vector<std::string> ra_args = {"--report", o.beacon};
        const bool spawned = fns::updater::relaunch(o.instexe, ra_args);
        // relaunch 成功不返回（ExitProcess）；返回 false＝拉起失败，进程继续。
        emit_err("relaunch", spawned ? UpdateError::IoError : UpdateError::IoError);
        return 13;
    }

    std::fprintf(stderr, "unknown cmd %s\n", o.cmd.c_str());
    return 2;
}
