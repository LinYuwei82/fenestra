# WP-6 发布链↔客户端契约测试（由 ctest `release_chain_v2` 调用）。
# 入参：-DPYTHON3=.. -DSIGNER=.. -DPROBE=.. -DROOT=<仓根> -DOUT=..
# 真件＝gen_release_manifest.py（清单口径）＋ fns-sign（信封与身份闸门）＋ v2 客户端探针
# （信任根读通与四类必拒）。桩＝假资产与假私钥（RFC 8032 测试向量，非发布密钥）。
cmake_minimum_required(VERSION 3.20)

foreach(required PYTHON3 SIGNER PROBE ROOT OUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "缺少 -D${required}")
    endif()
endforeach()

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/assets" "${OUT}/scan" "${OUT}/fromyml" "${OUT}/nokeyid")

# RFC 8032 §7.1 第 1 组向量（seed||public）——仅测试签名用，与任何发布密钥无关。
set(SIGNING_KEY
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
set(PUBLIC_KEY
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
set(VERSION 1.4.2)
set(PRODUCT chain)
set(KEY_ID chain-2026)
set(BASE_URL "https://example.invalid/releases/download/v${VERSION}")

# ---------- 假资产：三平台×双形态，命名按 CI 真实产物 ----------
set(ASSET_WINDOWS_EXE "${OUT}/assets/Fenestra-${VERSION}-windows-x64-unsigned.exe")
file(WRITE "${ASSET_WINDOWS_EXE}" "nsis installer bytes for the chain test")
file(WRITE "${OUT}/assets/Fenestra-${VERSION}-windows-x64.zip" "portable zip bytes")
file(WRITE "${OUT}/assets/Fenestra-${VERSION}-macos-arm64.dmg" "mac dmg arm64 bytes")
file(WRITE "${OUT}/assets/Fenestra-${VERSION}-macos.zip" "mac zip universal bytes")
file(WRITE "${OUT}/assets/Fenestra-${VERSION}-linux-x64.AppImage" "linux appimage bytes")
file(WRITE "${OUT}/assets/Fenestra-${VERSION}-linux-x64.tar.gz" "linux tarball bytes")

# ---------- 捕获口径：OUTPUT_FILE＋file(READ) ----------
# 与 test_cli_release／test_cli_package 同规（那份的行 29 注释是原始判例）：Windows 上
# execute_process 的 OUTPUT_VARIABLE 会把子进程字节按系统 ANSI 码页转成 UTF-8——GBK 真机
# （chcp 936）上「latest.yml 核对一致」这类中文判据因此永不匹配（2026-12-07 H255 实测：
# 同一串 UTF-8 字节，落盘＝原字节，经 OUTPUT_VARIABLE＝被按 cp936 解码后重编码）。
function(cap_run outvar errvar rcvar)
    set(cap_out "${OUT}/.cap-out")
    set(cap_err "${OUT}/.cap-err")
    file(WRITE "${cap_out}" "")
    file(WRITE "${cap_err}" "")
    execute_process(COMMAND ${ARGN} OUTPUT_FILE "${cap_out}" ERROR_FILE "${cap_err}"
                    RESULT_VARIABLE cap_rc)
    file(READ "${cap_out}" cap_out_text)
    file(READ "${cap_err}" cap_err_text)
    set(${outvar} "${cap_out_text}" PARENT_SCOPE)
    set(${errvar} "${cap_err_text}" PARENT_SCOPE)
    set(${rcvar} "${cap_rc}" PARENT_SCOPE)
endfunction()

# ---------- 1) 扫描模式：payload＋信封 ----------
# 扫描模式跑一遍生成器（ARGS 透传 --key-id／--from-latest-yml 等）。
function(run_gen name outdir)
    set(ENV{FNS_UPDATE_SIGNING_KEY} "${SIGNING_KEY}")
    set(ENV{FNS_ORCHESTRATION} 1)
    cap_run(out err rc "${PYTHON3}" "${ROOT}/scripts/gen_release_manifest.py"
            --assets "${OUT}/assets" --out-dir "${outdir}"
            --version "${VERSION}" --release-seq 7 --channel stable
            --base-url "${BASE_URL}" --notes "Fenestra ${VERSION} (stable)"
            --product "${PRODUCT}" ${ARGN} --signer "${SIGNER}")
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "[${name}] 清单生成退出 ${rc}\n${out}\n${err}")
    endif()
    set(${name}_OUT "${out}" PARENT_SCOPE)
endfunction()

run_gen(scan "${OUT}/scan" --key-id "${KEY_ID}")
foreach(expected "manifest payload: manifest-feed.payload.json files=6"
                   "manifest signed -> manifest-feed.json key_id=${KEY_ID}")
    if(NOT scan_OUT MATCHES "${expected}")
        message(FATAL_ERROR "[scan] stdout 缺判据「${expected}」: ${scan_OUT}")
    endif()
endforeach()
foreach(path "${OUT}/scan/manifest-feed.payload.json" "${OUT}/scan/manifest-feed.json")
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "产物缺失: ${path}")
    endif()
endforeach()
file(READ "${OUT}/scan/manifest-feed.json" ENVELOPE)
if(ENVELOPE MATCHES "-----BEGIN")
    message(FATAL_ERROR "信封里出现了私钥形态")
endif()

# ---------- 2) 客户端读通（真信封）＋四类必拒 ----------
cap_run(probe_out probe_err probe_rc "${PROBE}" "${OUT}/scan/manifest-feed.json"
        "${OUT}/scan/manifest-feed.payload.json" "${ASSET_WINDOWS_EXE}"
        "${PRODUCT}" "${VERSION}" 7 "${KEY_ID}" "${OUT}/probe")
if(NOT probe_rc EQUAL 0)
    message(FATAL_ERROR "[probe] 未通过（exit ${probe_rc}）\n${probe_out}\n${probe_err}")
endif()
if(NOT probe_out MATCHES "release_chain_v2_probe: ALL PASS")
    message(FATAL_ERROR "[probe] 缺收尾判据行: ${probe_out}")
endif()

# ---------- 3) 不带 --key-id＝信封里没有该格（单钥部署不被强加标签） ----------
run_gen(nokeyid "${OUT}/nokeyid")
file(READ "${OUT}/nokeyid/manifest-feed.json" ENVELOPE_PLAIN)
if(ENVELOPE_PLAIN MATCHES "key_id")
    message(FATAL_ERROR "[nokeyid] 未给标签却写了 key_id（客户端会按标签选钥）")
endif()

# ---------- 4) latest.yml 往返：同一输入两模式必须产出同一字节清单 ----------
file(WRITE "${OUT}/to_yml.py"
[[import json
import pathlib
import sys

payload = json.loads(pathlib.Path(sys.argv[1]).read_text(encoding="utf-8"))
tamper = len(sys.argv) > 3 and sys.argv[3] == "--tamper"
lines = [f"version: {payload['version']}", "files:"]
for entry in payload["files"]:
    digest = entry["sha512"]
    if tamper:
        digest = ("A" if digest[-1] != "A" else "B") + digest[:-1]
    name = entry["url"].rsplit("/", 1)[-1]
    lines += [f"  - url: {name}", f"    sha512: {digest}", f"    size: {entry['size']}"]
# electron 的顶层标量：解析器必须容忍（并忽略）这几格。
lines += [f"path: {payload['files'][0]['url'].rsplit('/', 1)[-1]}",
          f"sha512: {payload['files'][0]['sha512']}",
          "releaseDate: '2026-12-07T00:00:00.000Z'"]
pathlib.Path(sys.argv[2]).write_text("\n".join(lines) + "\n", encoding="utf-8")
]])
cap_run(yml_out yml_err yml_rc "${PYTHON3}" "${OUT}/to_yml.py"
        "${OUT}/scan/manifest-feed.payload.json" "${OUT}/latest.yml")
if(NOT yml_rc EQUAL 0)
    message(FATAL_ERROR "[fixture] latest.yml 生成失败: ${yml_out}${yml_err}")
endif()
# 同 seq／同输入⇒两模式必须产出逐字节相同的清单（否则清单口径有了两个真源）。
cap_run(ry_out ry_err ry_rc "${PYTHON3}" "${ROOT}/scripts/gen_release_manifest.py"
        --assets "${OUT}/assets" --out-dir "${OUT}/fromyml"
        --version "${VERSION}" --release-seq 7 --channel stable
        --base-url "${BASE_URL}" --notes "Fenestra ${VERSION} (stable)"
        --product "${PRODUCT}"
        --key-id "${KEY_ID}" --from-latest-yml "${OUT}/latest.yml" --signer "${SIGNER}")
if(NOT ry_rc EQUAL 0)
    message(FATAL_ERROR "[from-yml] 生成失败（exit ${ry_rc}）: ${ry_out}${ry_err}")
endif()
foreach(path "${OUT}/fromyml/manifest-feed.payload.json" "${OUT}/fromyml/manifest-feed.json")
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "[from-yml] 产物缺失: ${path}")
    endif()
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
                "${OUT}/scan/manifest-feed.payload.json"
                "${OUT}/fromyml/manifest-feed.payload.json"
                RESULT_VARIABLE cmp_rc)
if(NOT cmp_rc EQUAL 0)
    message(FATAL_ERROR "[from-yml] 两模式产出的 payload 字节不同（清单口径出现双真源）")
endif()
if(NOT ry_out MATCHES "latest.yml 核对一致")
    message(FATAL_ERROR "[from-yml] 未落盘核对判据行: ${ry_out}")
endif()

# ---------- 5) 反向锚：latest.yml 摘要与盘上不符＝必须停手（不得照抄错误摘要） ----------
cap_run(bad_out bad_err bad_rc "${PYTHON3}" "${OUT}/to_yml.py"
        "${OUT}/scan/manifest-feed.payload.json" "${OUT}/latest-bad.yml" --tamper)
if(NOT bad_rc EQUAL 0)
    message(FATAL_ERROR "[fixture] 篡改版 latest.yml 生成失败: ${bad_out}${bad_err}")
endif()
cap_run(tam_out tam_err tam_rc "${PYTHON3}" "${ROOT}/scripts/gen_release_manifest.py"
        --assets "${OUT}/assets" --out-dir "${OUT}/bad"
        --version "${VERSION}" --release-seq 9 --channel stable
        --base-url "${BASE_URL}" --product "${PRODUCT}"
        --from-latest-yml "${OUT}/latest-bad.yml" --signer "${SIGNER}")
if(tam_rc EQUAL 0)
    message(FATAL_ERROR "[反向锚] 摘要不符仍退出 0＝latest.yml 被无条件采信")
endif()
if(NOT tam_out MATCHES "盘上 SHA-512 与 latest.yml 不符")
    message(FATAL_ERROR "[反向锚] 红因未落在点名判据: ${tam_out}")
endif()

# ---------- 6) fns-sign 拒签旧形态清单（发布链产不出会被客户端拒绝的信封） ----------
file(WRITE "${OUT}/v1-payload.json"
     "{\"schema\":1,\"product\":\"chain\",\"version\":\"1.4.2\",\"release_seq\":7,\"channel\":\"stable\",\"url\":\"${BASE_URL}/a.exe\",\"sha256\":\"00\",\"size\":1,\"notes\":\"\"}")
file(WRITE "${OUT}/secret.hex" "${SIGNING_KEY}\n")
cap_run(v1_out v1_err v1_rc "${SIGNER}" sign --manifest "${OUT}/v1-payload.json"
        --key "${OUT}/secret.hex" --out "${OUT}/v1-envelope.json")
if(v1_rc EQUAL 0)
    message(FATAL_ERROR "[反向锚] fns-sign 仍肯签 schema 1 清单")
endif()
if(NOT v1_err MATCHES "不在认领范围")
    message(FATAL_ERROR "[反向锚] 拒签原因未点名身份闸门: ${v1_err}")
endif()
if(EXISTS "${OUT}/v1-envelope.json")
    message(FATAL_ERROR "[反向锚] 拒签仍落了信封文件")
endif()

# ---------- 7) verify 通道：公钥重验＋key_id 一致；换标签必须红 ----------
file(WRITE "${OUT}/public.hex" "${PUBLIC_KEY}\n")
cap_run(vf_out vf_err vf_rc "${SIGNER}" verify
        --manifest "${OUT}/scan/manifest-feed.payload.json"
        --envelope "${OUT}/scan/manifest-feed.json" --key "${OUT}/public.hex"
        --key-id "${KEY_ID}")
if(NOT vf_rc EQUAL 0)
    message(FATAL_ERROR "[verify] 正向验签失败: ${vf_out}${vf_err}")
endif()
cap_run(vf2_out vf2_err vf2_rc "${SIGNER}" verify
        --manifest "${OUT}/scan/manifest-feed.payload.json"
        --envelope "${OUT}/scan/manifest-feed.json" --key "${OUT}/public.hex"
        --key-id "other-label")
if(vf2_rc EQUAL 0)
    message(FATAL_ERROR "[反向锚] key_id 不符仍验签通过（多钥轮换形同空转）")
endif()
file(REMOVE "${OUT}/secret.hex")
if(EXISTS "${OUT}/secret.hex")
    message(FATAL_ERROR "私钥临时件未清除")
endif()

message(STATUS "release_chain_v2: 发布链↔客户端契约全绿（扫描/yml 往返/无标签/三类反向/验签）")
