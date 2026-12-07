# 验证 fns release WP-D 执行链（#10，docs/catchup-release-chain.md §4/§5.2/§5.3）：
#   交互门安全侧、state.json 断点续传、digest 判等跳过、半发布冲突停手、未签禁传硬断言、
#   公钥不符红列、私钥物化不留残件。
# 远端＝桩：gh/git 走 ${OUT}/stubbin（零真实网络/远端写，写操作一律记 journal.log 供零写断言）。
# 真件＝fns-sign（-DSIGNER）与 scripts/gen_release_manifest.py（-DROOT）——签名/清单口径为实物证据。
# 用法: cmake -DCLI=<fns> -DSIGNER=<fns-sign> -DROOT=<repo> -DOUT=<dir> -P test_cli_release_exec.cmake
# 注册＝全平台：桩 POSIX 面＝sh，Windows 面＝.cmd(CRLF)＋PowerShell（CI windows runner 有 pwsh）。

if(NOT DEFINED CLI OR NOT DEFINED SIGNER OR NOT DEFINED ROOT OR NOT DEFINED OUT)
    message(FATAL_ERROR "usage: cmake -DCLI=<fns> -DSIGNER=<fns-sign> -DROOT=<repo> -DOUT=<dir> -P this.cmake")
endif()

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/keys" "${OUT}/stubbin" "${OUT}/tmp" "${OUT}/fake-root/scripts")

# RFC 8032 §7.1 第 1 组（同 updater/tests/sign_test.cpp）：128-hex＝seed||public。
set(SEED "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
set(PUB64 "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
set(WRONG64 "1111111111111111111111111111111111111111111111111111111111111111")
set(SHA40 "1111111111111111111111111111111111111111")
file(WRITE "${OUT}/keys/exec.hex" "${SEED}${PUB64}\n")

configure_file("${ROOT}/scripts/gen_release_manifest.py"
               "${OUT}/fake-root/scripts/gen_release_manifest.py" COPYONLY)

if(WIN32)
    # —— Windows 桩＝.cmd 转发 PowerShell（产品侧 rel_quote＝双引号、cmd 解析天然兼容）。
    #    判例＝.cmd 必须 CRLF：LF 版批处理在 Win200 真机实测「零报错零产物」静默失效。——
    file(WRITE "${OUT}/stubbin/gh.cmd"
         "@echo off\r\npowershell -NoProfile -ExecutionPolicy Bypass -File \"%~dp0gh.ps1\" %*\r\n")
    file(WRITE "${OUT}/stubbin/git.cmd"
         "@echo off\r\npowershell -NoProfile -ExecutionPolicy Bypass -File \"%~dp0git.ps1\" %*\r\n")
    file(WRITE "${OUT}/stubbin/gh.ps1" [==[
$ErrorActionPreference = 'Stop'
$S = $env:GH_STUB_DIR
if (-not $S) { exit 2 }
$assetDir = Join-Path $S 'assets'
New-Item -ItemType Directory -Force -Path $assetDir | Out-Null
$a = @($args)
if ($a.Count -lt 3 -or $a[0] -ne 'release') { exit 2 }
$op = [string]$a[1]
$tag = [string]$a[2]
$json = ''; $jq = ''; $dir = ''; $pattern = ''; $file = ''; $latest = ''
$i = 3
while ($i -lt $a.Count) {
    $k = [string]$a[$i]
    if ($k -eq '--json') { $json = [string]$a[$i + 1]; $i += 2 }
    elseif ($k -eq '--jq') { $jq = [string]$a[$i + 1]; $i += 2 }
    elseif ($k -eq '--dir') { $dir = [string]$a[$i + 1]; $i += 2 }
    elseif ($k -eq '--pattern') { $pattern = [string]$a[$i + 1]; $i += 2 }
    elseif ($k -eq '--repo' -or $k -eq '--target' -or $k -eq '--title' -or $k -eq '--notes-file') { $i += 2 }
    elseif ($k -eq '--draft') { $i += 1 }
    elseif ($k -eq '--draft=false') { $i += 1 }
    elseif ($k -eq '--latest') { $latest = 'true'; $i += 1 }
    elseif ($k.StartsWith('-')) { $i += 1 }
    else { $file = $k; $i += 1 }
}
function HexOf($p) {
    # 摘要失败必须显形：PS 错误记录（`+ ~~~~` 之类）混进 digest 面会被产品侧读成「内容不同」＝假冲突。
    # 失败时返回不带 sha256: 前缀的哨兵串＋压平的异常文本，让 CI 日志一眼看到抛错原因。
    # 主用 certutil＝系统 exe，不依赖 PowerShell 模块自动加载（判例：hosted runner 上 Get-FileHash
    # 报 CommandNotFound，而 Win200 真机可用＝同一桩在两机不同形）；与产品侧 local_sha256 同源。
    # certutil 摘要行＝空格分隔的小写十六进制对，某些版本连排；剥空格后按 64 位十六进制硬校验。
    try {
        $raw = & certutil -hashfile "$p" SHA256 2>&1
        if ($LASTEXITCODE -eq 0) {
            foreach ($l in $raw) {
                if ("$l" -match '^[0-9a-fA-F][0-9a-fA-F ]{59,}$') {
                    $hex = ("$l" -replace '\s', '').ToLower()
                    if ($hex -match '^[0-9a-f]{64}$') { return $hex }
                }
            }
        }
        return (Get-FileHash -Algorithm SHA256 -LiteralPath $p).Hash.ToLower()
    } catch {
        $msg = ($_.Exception.Message -replace '\s+', ' ')
        if ($msg.Length -gt 120) { $msg = $msg.Substring(0, 120) }
        return ('digest-fail:' + (Split-Path -Leaf $p) + ':' + $msg)
    }
}
function Journal($line) { Add-Content -LiteralPath (Join-Path $S 'journal.log') -Value $line }
if ($op -eq 'view') {
    if (-not (Test-Path -LiteralPath (Join-Path $S 'exists'))) { Write-Output 'HTTP 404: Not Found'; exit 1 }
    if ($json -eq 'tagName') { Write-Output $tag }
    elseif ($json -eq 'isDraft') {
        if (Test-Path -LiteralPath (Join-Path $S 'draft')) { Write-Output 'true' } else { Write-Output 'false' }
    } elseif ($json -eq 'assets') {
        # 判据面＝--jq 按「面」匹配，不按整串精确匹配：PowerShell 对 -File 参数的引号处理随版本而变
        # （hosted runner 5.1 与 Win200 5.1 实测不同形），精确匹配会在引号残留时静默落到名称分支，
        # 使 digest 面从未被真正调用（＝digest 判等假绿）。两面对不上＝显式红，不再静默给名称。
        $faces = 0
        foreach ($f in (Get-ChildItem -LiteralPath $assetDir -File | Sort-Object Name)) {
            $faces += 1
            if ($jq -like '*digest*') {
                if ($env:GH_STUB_BAD_DIGEST) { Write-Output ('gh-stub: digest unavailable: ' + $f.Name); continue }
                $hv = HexOf $f.FullName
                if ($hv -match '^[0-9a-f]{64}$') { Write-Output ('sha256:' + $hv) }
                else { Write-Output $hv }
            }
            elseif ($jq -like '*name*') { Write-Output $f.Name }
            else { Write-Error ('stub-gh: unknown --jq for --json assets: [' + $jq + ']'); exit 3 }
        }
        if ($faces -gt 0 -and $jq -notlike '*digest*' -and $jq -notlike '*name*') { exit 3 }
    } else { exit 2 }
    exit 0
}
if ($op -eq 'create') {
    New-Item -ItemType File -Force -Path (Join-Path $S 'exists') | Out-Null
    New-Item -ItemType File -Force -Path (Join-Path $S 'draft') | Out-Null
    Journal ('create ' + $tag)
    Write-Output ('stub-gh: created draft ' + $tag)
    exit 0
}
if ($op -eq 'upload') {
    if (-not $file -or -not (Test-Path -LiteralPath $file)) { exit 1 }
    Copy-Item -LiteralPath $file -Destination $assetDir -Force
    Journal ('upload ' + $tag + ' ' + (Split-Path -Leaf $file))
    exit 0
}
if ($op -eq 'edit') {
    Remove-Item -LiteralPath (Join-Path $S 'draft') -Force -ErrorAction SilentlyContinue
    # --latest 落账＝stable 发布必须钉「最新版本」（与 POSIX 桩同纪律）。
    if ($latest) { New-Item -ItemType File -Force -Path (Join-Path $S 'latest') | Out-Null }
    Journal ('publish ' + $tag)
    Write-Output ('stub-gh: published ' + $tag)
    exit 0
}
if ($op -eq 'download') {
    if (-not $pattern -or -not $dir) { exit 1 }
    $src = Join-Path $assetDir $pattern
    if (-not (Test-Path -LiteralPath $src)) { exit 1 }
    Copy-Item -LiteralPath $src -Destination $dir -Force
    Write-Output $pattern
    exit 0
}
exit 2
]==])
    file(WRITE "${OUT}/stubbin/git.ps1" [==[
$ErrorActionPreference = 'Stop'
$T = $env:STUB_TAGS_FILE
$S = $env:GH_STUB_DIR
if (-not $T -or -not $S) { exit 2 }
if (-not (Test-Path -LiteralPath $T)) { New-Item -ItemType File -Force -Path $T | Out-Null }
$a = @($args)
if ($a.Count -ge 3 -and $a[0] -eq '-C') { $a = @($a[2..($a.Count - 1)]) }
$op = [string]$a[0]
if ($op -eq 'ls-remote') {
    $want = ''
    if ($a.Count -ge 4) { $want = ([string]$a[3]).Trim() }
    foreach ($raw in (Get-Content -LiteralPath $T)) {
        $name = ([string]$raw).Trim()
        if (-not $name) { continue }
        $line = 'refs/tags/' + $name
        if ($want -and $line -ne $want) { continue }
        Write-Output ('aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa' + "`t" + $line)
        if ($name -eq 'v1.0.0') {
            Write-Output ('bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb' + "`t" + $line + '^{}')
        }
    }
    exit 0
}
if ($op -eq 'rev-parse') {
    if ($a.Count -ge 2 -and $a[1] -eq 'HEAD') {
        Write-Output '1111111111111111111111111111111111111111'
        exit 0
    }
    exit 1
}
if ($op -eq 'push') {
    $refspec = ''
    if ($a.Count -ge 3) { $refspec = [string]$a[2] }
    $idx = $refspec.LastIndexOf(':')
    $tag = if ($idx -ge 0) { $refspec.Substring($idx + 1) } else { $refspec }
    Add-Content -LiteralPath (Join-Path $S 'journal.log') -Value ('push ' + $tag)
    Add-Content -LiteralPath $T -Value $tag
    exit 0
}
exit 0
]==])
else()
# —— 桩 gh：只实现发布链用到的 5 个子命令，远端模型＝exists/draft/assets 目录 ——
file(WRITE "${OUT}/stubbin/gh" [==[#!/bin/sh
set -u
: "${GH_STUB_DIR:?GH_STUB_DIR}"
S="$GH_STUB_DIR"
A="$S/assets"
mkdir -p "$A"
if [ "$1" != release ]; then echo "stub-gh: unsupported: $*" >&2; exit 2; fi
op="$2"; tag="$3"; shift 3
json=""; jqexpr=""; dir=""; pattern=""; file=""; draftflag=""; latest=""
while [ $# -gt 0 ]; do
  case "$1" in
    --json) json="${2:-}"; shift 2; continue ;;
    --jq) jqexpr="${2:-}"; shift 2; continue ;;
    --dir) dir="${2:-}"; shift 2; continue ;;
    --pattern) pattern="${2:-}"; shift 2; continue ;;
    --repo|--target|--title|--notes-file) shift 2; continue ;;
    --draft) draftflag=true ;;
    --draft=false) draftflag=false ;;
    --prerelease) ;;
    --latest) latest=true ;;
    -*) ;;
    *) file="$1" ;;
  esac
  shift
done
hex_of() {
  if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1
  else shasum -a 256 "$1" | cut -d' ' -f1; fi
}
case "$op" in
  view)
    if [ ! -f "$S/exists" ]; then echo "HTTP 404: Not Found"; exit 1; fi
    case "$json" in
      tagName) echo "$tag" ;;
      isDraft) if [ -f "$S/draft" ]; then echo true; else echo false; fi ;;
      assets)
        # 与 Windows 桩同纪律：--jq 按「面」匹配，两面对不上＝红。精确匹配会在引号残留时
        # 静默落到名称分支＝digest 判等从未被真正调用（假绿），平台两侧都要堵住。
        faces=0
        for f in "$A"/*; do
          [ -e "$f" ] || continue
          faces=$((faces + 1))
          case "$jqexpr" in
            *digest*)
              if [ -n "${GH_STUB_BAD_DIGEST:-}" ]; then echo "gh-stub: digest unavailable: $(basename "$f")"; continue; fi
              echo "sha256:$(hex_of "$f")" ;;
            *name*) basename "$f" ;;
            *) echo "stub-gh: unknown --jq for --json assets: [$jqexpr]" >&2; exit 3 ;;
          esac
        done
        if [ "$faces" -gt 0 ]; then
          case "$jqexpr" in
            *digest*|*name*) ;;
            *) exit 3 ;;
          esac
        fi ;;
      *) echo "stub-gh: unsupported --json $json" >&2; exit 2 ;;
    esac ;;
  create)
    : > "$S/exists"; : > "$S/draft"
    echo "create $tag" >> "$S/journal.log"
    echo "stub-gh: created draft $tag" ;;
  upload)
    if [ ! -f "$file" ]; then echo "stub-gh: missing asset $file" >&2; exit 1; fi
    cp "$file" "$A/"
    echo "upload $tag $(basename "$file")" >> "$S/journal.log" ;;
  edit)
    rm -f "$S/draft"
    # --latest 落账＝stable 发布必须钉「最新版本」（legacy create --latest 的终态对等）。
    if [ "$latest" = true ]; then : > "$S/latest"; fi
    echo "publish $tag" >> "$S/journal.log"
    echo "stub-gh: published $tag" ;;
  download)
    if [ ! -f "$A/$pattern" ]; then echo "stub-gh: no assets match $pattern" >&2; exit 1; fi
    cp "$A/$pattern" "$dir/"
    echo "$pattern" ;;
  *) echo "stub-gh: unsupported op $op" >&2; exit 2 ;;
esac
exit 0
]==])

# —— 桩 git：ls-remote 读 tag 清单文件，push 落账（＝幂等续跑的依据）——
file(WRITE "${OUT}/stubbin/git" [==[#!/bin/sh
set -u
: "${STUB_TAGS_FILE:?STUB_TAGS_FILE}"
: "${GH_STUB_DIR:?GH_STUB_DIR}"
T="$STUB_TAGS_FILE"
if [ ! -f "$T" ]; then : > "$T"; fi
if [ "$1" = -C ]; then shift 2; fi
case "$1" in
  ls-remote)
    want="${4:-}"
    while IFS= read -r name; do
      [ -n "$name" ] || continue
      line="refs/tags/$name"
      if [ -n "$want" ] && [ "$line" != "$want" ]; then continue; fi
      printf 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\t%s\n' "$line"
      # v1.0.0 附一行剥皮行＝验证 tag 计数去重（朴素按行计数会多算一个 seq）。
      if [ "$name" = "v1.0.0" ]; then
        printf 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\t%s\n' "$line^{}"
      fi
    done < "$T"
    exit 0 ;;
  rev-parse)
    case "$2" in
      HEAD) echo "1111111111111111111111111111111111111111"; exit 0 ;;
      *) exit 1 ;;
    esac ;;
  tag) exit 0 ;;
  remote) exit 0 ;;
  push)
    refspec="${3:-}"
    echo "push ${refspec##*:}" >> "$GH_STUB_DIR/journal.log"
    echo "${refspec##*:}" >> "$T"
    exit 0 ;;
  *) exit 0 ;;
esac
]==])

    execute_process(COMMAND chmod +x "${OUT}/stubbin/gh" "${OUT}/stubbin/git")
endif()
# 框架 scripts 的 mac 签名脚本＝无凭据 no-op（§5.3 黄列降级路径）。
if(WIN32)
    # Windows 面同形 no-op：sign(binary) 在 windows 令牌下只走 pwsh 分支（§5.4），
    # 回显 signed 会触发重跑 package（夹具无真 build 目录）＝故意走 skipped(no-credential)。
    # orch-win.txt＝CLI 置 FNS_ORCHESTRATION 的旁证（弃用提示抑制契约，#10 WP-F）。
    file(WRITE "${OUT}/fake-root/scripts/sign_windows.ps1"
         "$dir = Split-Path -Parent $MyInvocation.MyCommand.Path\r\n"
         "Set-Content -LiteralPath (Join-Path $dir 'orch-win.txt') -Value ('orch=' + $(if ($env:FNS_ORCHESTRATION) { $env:FNS_ORCHESTRATION } else { 'absent' }))\r\n"
         "Write-Output 'sign_windows: status: skipped(no-credential)'\r\nexit 0\r\n")
endif()
file(WRITE "${OUT}/fake-root/scripts/sign_macos.sh" [==[#!/bin/sh
echo "orch=${FNS_ORCHESTRATION:-absent}" > "$(dirname "$0")/orch-mac.txt"
echo 'sign_macos: status: skipped(no-credential)'
exit 0
]==])

# —— WP-11 夹具：keyless 项目（trust_tier=simple，无 secret_key_ref／无 public_key）——
function(make_keyless_project name)
    file(MAKE_DIRECTORY "${OUT}/${name}")
    file(WRITE "${OUT}/${name}/Fenestra.toml"
"[app]
name = \"chain\"
version = \"9.9.9\"

[release]
targets = [\"zip\"]
channel = \"stable\"
github_repo = \"fns-test/stub\"
tag_prefix = \"v\"
trust_tier = \"simple\"
")
endfunction()

# —— 夹具：项目 toml（secret_key_ref 走 §5.1 白名单的 env: 路径形态）——
function(make_project name public_key)
    file(MAKE_DIRECTORY "${OUT}/${name}")
    file(WRITE "${OUT}/${name}/Fenestra.toml"
"[app]
name = \"chain\"
version = \"9.9.9\"

[release]
targets = [\"zip\"]
channel = \"stable\"
secret_key_ref = \"env:FNS_EXEC_KEY\"
public_key = \"${public_key}\"
github_repo = \"fns-test/stub\"
tag_prefix = \"v\"
")
endfunction()

# 状态表夹具：done 列表（逗号串）＋ seq；with_assets＝另植两个跨平台资产。
function(seed_state name seq done_csv with_assets)
    set(res "${OUT}/${name}/.fns-release/9.9.9")
    file(MAKE_DIRECTORY "${res}/assets" "${res}/manifests")
    if(with_assets)
        file(WRITE "${res}/assets/stub-macos-9.9.9.zip" "stub-macos-artifact-v1\n")
        file(WRITE "${res}/assets/stub-linux-9.9.9.zip" "stub-linux-artifact-v1\n")
    endif()
    set(items "")
    string(REPLACE "," ";" parts "${done_csv}")
    foreach(p IN LISTS parts)
        if(items STREQUAL "")
            set(items "\"${p}\"")
        else()
            set(items "${items}, \"${p}\"")
        endif()
    endforeach()
    file(WRITE "${res}/state.json"
         "{\"version\": \"9.9.9\", \"tag\": \"v9.9.9\", \"seq\": \"${seq}\", \"sha\": \"${SHA40}\", \"done\": [${items}]}\n")
endfunction()

function(journal_lines gh_name var)
    set(path "${OUT}/${gh_name}/journal.log")
    if(EXISTS "${path}")
        file(READ "${path}" body)
        string(STRIP "${body}" body)
        string(REGEX MATCHALL "[^\n]+" hits "${body}")
        list(LENGTH hits count)
    else()
        set(count 0)
    endif()
    set(${var} "${count}" PARENT_SCOPE)
endfunction()

# chain_run(NAME x GH gh-main TAGS tags-main [EXPECT_ZERO] [EXPECT_ANY] [EXPECT_CODE re] [ARGS --yes] [OUT var])
function(chain_run)
    cmake_parse_arguments(CR "EXPECT_ZERO;EXPECT_ANY" "NAME;GH;TAGS;EXPECT_CODE;OUT" "ARGS" ${ARGN})
    file(MAKE_DIRECTORY "${OUT}/${CR_GH}")
    if(NOT EXISTS "${OUT}/${CR_TAGS}")
        file(WRITE "${OUT}/${CR_TAGS}" "")
    endif()
    # CMake 3.x 无 execute_process ENVIRONMENT＝临时 set(ENV{})（同 test_cli_release 判例）。
    set(ENV{GH_STUB_DIR} "${OUT}/${CR_GH}")
    set(ENV{STUB_TAGS_FILE} "${OUT}/${CR_TAGS}")
    set(ENV{FNS_EXEC_KEY} "${OUT}/keys/exec.hex")
    set(ENV{FNS_SIGN_PATH} "${SIGNER}")
    set(ENV{FENESTRA_ROOT} "${OUT}/fake-root")
    # 临时私钥目录锚定＝POSIX 读 TMPDIR，Windows 的 temp_directory_path 读 TMP/TEMP（判残件的前提）。
    set(ENV{TMPDIR} "${OUT}/tmp")
    if(WIN32)
        set(ENV{TMP} "${OUT}/tmp")
        set(ENV{TEMP} "${OUT}/tmp")
    endif()
    if(NOT "$ENV{PATH}" MATCHES "stubbin")
        if(WIN32)
            set(ENV{PATH} "${OUT}/stubbin;$ENV{PATH}")
        else()
            set(ENV{PATH} "${OUT}/stubbin:$ENV{PATH}")
        endif()
    endif()
    file(WRITE "${OUT}/.cap-out" "")
    file(WRITE "${OUT}/.cap-err" "")
    # INPUT_FILE /dev/null＝确定性非交互终端（交互门安全侧判据不依赖 ctest 的 stdin 实况）；
    # Windows 无 /dev/null＝同效空文件。
    if(WIN32)
        set(stdin_dev "${OUT}/.stdin-empty")
        file(WRITE "${stdin_dev}" "")
    else()
        set(stdin_dev "/dev/null")
    endif()
    execute_process(
        COMMAND "${CLI}" release ${CR_ARGS} --dir "${OUT}/${CR_NAME}"
        RESULT_VARIABLE result
        INPUT_FILE "${stdin_dev}"
        OUTPUT_FILE "${OUT}/.cap-out"
        ERROR_FILE "${OUT}/.cap-err")
    file(READ "${OUT}/.cap-out" output)
    file(READ "${OUT}/.cap-err" error)
    set(all "${output}${error}")
    string(REPLACE "\n" " | " all "${all}")
    if(CR_EXPECT_ZERO)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "[${CR_NAME}] exit ${result} != 0: ${all}")
        endif()
    elseif(NOT CR_EXPECT_ANY)
        if(result EQUAL 0)
            message(FATAL_ERROR "[${CR_NAME}] expected failure but exit 0: ${all}")
        endif()
    endif()
    if(DEFINED CR_EXPECT_CODE AND NOT all MATCHES "${CR_EXPECT_CODE}")
        message(FATAL_ERROR "[${CR_NAME}] output lacks marker /${CR_EXPECT_CODE}/: ${all}")
    endif()
    set(${CR_OUT} "${all}" PARENT_SCOPE)
endfunction()

# 远端已有 2 个 v* tag（v1.0.0 带剥皮行）＝plan 应推导 seq=3。
file(WRITE "${OUT}/tags-seq" "v1.0.0\nv2.0.0\n")
file(WRITE "${OUT}/tags-main" "v1.0.0\nv2.0.0\n")

# 0) tag 计数去重＋HEAD 解析＝plan 产出的 seq/sha（桩 git 只给 2 个 tag，其中 1 个带剥皮行）。
make_project(seqproj "${PUB64}")
chain_run(NAME seqproj GH gh-seq TAGS tags-seq EXPECT_CODE "fns: plan: tag=v9\\.9\\.9 seq=3 sha=${SHA40}"
    ARGS --yes OUT seq_out)
if(NOT seq_out MATCHES "停在 build")
    message(FATAL_ERROR "build 失败未落状态表续跑提示: ${seq_out}")
endif()
if(NOT seq_out MATCHES "已完成: plan")
    message(FATAL_ERROR "plan 成功未记入状态表: ${seq_out}")
endif()

# 主链夹具：plan/build/package 走「已完成跳过」，资产由夹具植入（真实 fns build/package 不在本用例面）。
make_project(chain "${PUB64}")
seed_state(chain 3 "plan,build,package" 1)

# 1) 交互门＝非交互且未传 --yes 时停（P6 安全侧），远端零写。
journal_lines(gh-main j0)
if(NOT j0 EQUAL 0)
    message(FATAL_ERROR "夹具阶段 gh 桩已有写记录: ${j0}")
endif()
chain_run(NAME chain GH gh-main TAGS tags-main EXPECT_CODE "非交互终端且未传 --yes＝停" OUT gate_out)
if(NOT gate_out MATCHES "私钥已物化为 0600 临时文件")
    message(FATAL_ERROR "sign(manifest) 未走 §5.2 物化: ${gate_out}")
endif()
if(NOT gate_out MATCHES "即将写远端（默认停等确认，§4 安全侧）")
    message(FATAL_ERROR "门前未打印写入计划: ${gate_out}")
endif()
if(NOT gate_out MATCHES "· publish v9\\.9\\.9")
    message(FATAL_ERROR "写入计划未列出 publish: ${gate_out}")
endif()
# 门前的真实尾段（sign/verify 在门之前执行）＝私钥物化＋v2 单份多产物信封＋本地重验签全绿。
foreach(marker "sign\\(manifest\\): manifest-feed\\.json 已生成"
               "verify: manifest-feed\\.json 验签通过＋version 一致（seq=3）")
    if(NOT gate_out MATCHES "${marker}")
        message(FATAL_ERROR "门前尾段缺少标记: ${marker}")
    endif()
endforeach()
# 无凭据降级面＝mac 走 codesign/notarize 分支、Windows 走 pwsh authenticode 分支（§5.3/§5.4 同文案）。
if(APPLE OR WIN32)
    if(NOT gate_out MATCHES "黄列：§5\\.3 分级降级")
        message(FATAL_ERROR "无凭据未走 §5.3/§5.4 黄列降级: ${gate_out}")
    endif()
endif()
journal_lines(gh-main j1)
if(NOT j1 EQUAL 0)
    message(FATAL_ERROR "交互门停手后仍发生远端写: ${gate_out}")
endif()
if(EXISTS "${OUT}/gh-main/exists")
    message(FATAL_ERROR "交互门停手后远端出现草稿痕迹＝门未在写前置住")
endif()

# 2) --yes 全链：真件签清单→本地验签→上传草稿资产→推 tag→发布→status 全列通过。
chain_run(NAME chain GH gh-main TAGS tags-main EXPECT_ZERO ARGS --yes OUT full_out)
foreach(marker "交互门: --yes 直通"
               "upload-assets: 新上传 4 项（远端原有 0 项）"
               "release 链完成（status 全列通过）")
    if(NOT full_out MATCHES "${marker}")
        message(FATAL_ERROR "全链缺少标记: ${marker}")
    endif()
endforeach()
if(NOT EXISTS "${OUT}/gh-main/assets/manifest-feed.json")
    message(FATAL_ERROR "信封未随资产上传（§4 清单必须发布）")
endif()
if(EXISTS "${OUT}/gh-main/draft")
    message(FATAL_ERROR "publish-release 后草稿标记仍在＝发布未落地")
endif()
# 夹具 channel=stable ⇒ publish 必须带 --latest 钉最新版（legacy create --latest 终态对等，
# WP-F CI 收敛的语义缺口补齐；变异＝gh_publish 去掉 latest_flag 拼接，本断言红）。
if(NOT EXISTS "${OUT}/gh-main/latest")
    message(FATAL_ERROR "stable 全链 publish 未带 --latest 钉最新版")
endif()
if(NOT full_out MATCHES "\\[gitee\\] 预留")
    message(FATAL_ERROR "status 缺 Q5 预留列: ${full_out}")
endif()
journal_lines(gh-main j2)
if(NOT j2 EQUAL 7)
    message(FATAL_ERROR "远端写记录数＝${j2}，预期 4 upload＋1 create＋1 push tag＋1 publish: ${full_out}")
endif()
# §5.2 生命周期：临时私钥文件与 public.hex 均不留残件（全链跑完后）。
file(GLOB leftovers "${OUT}/tmp/T_fns_sign_*")
if(leftovers)
    message(FATAL_ERROR "私钥临时文件残留（§5.2 RAII 失效）: ${leftovers}")
endif()
if(EXISTS "${OUT}/chain/.fns-release/9.9.9/public.hex")
    message(FATAL_ERROR "verify 的 public.hex 未删除")
endif()

# 2a) #10 WP-F 编排标记旁证：CLI 调真实签名脚本时必置 FNS_ORCHESTRATION=1（弃用提示抑制
#     契约的调用点半边；半边＝test_cli_release 的直接调用面）。变异＝去掉调用点前缀，本案红。
if(APPLE)
    if(NOT EXISTS "${OUT}/fake-root/scripts/orch-mac.txt")
        message(FATAL_ERROR "sign_macos 桩未落旁证（调用点未跑到？）")
    endif()
    file(READ "${OUT}/fake-root/scripts/orch-mac.txt" orch_mac)
    if(NOT orch_mac MATCHES "orch=1")
        message(FATAL_ERROR "CLI 调 sign_macos.sh 未置 FNS_ORCHESTRATION=1: ${orch_mac}")
    endif()
endif()
if(WIN32)
    if(NOT EXISTS "${OUT}/fake-root/scripts/orch-win.txt")
        message(FATAL_ERROR "sign_windows 桩未落旁证（调用点未跑到？）")
    endif()
    file(READ "${OUT}/fake-root/scripts/orch-win.txt" orch_win)
    if(NOT orch_win MATCHES "orch=1")
        message(FATAL_ERROR "CLI 调 sign_windows.ps1 未置 FNS_ORCHESTRATION=1: ${orch_win}")
    endif()
endif()

# 2b) 清单调用面＝CLI 的 python 前缀须带 FNS_ORCHESTRATION=1。python3 桩过 -c 探测后在
#     清单调用处退出码 1＝CLI 失败回显路径（成功路径吞子输出＝假绿温床），回显行含标记实况。
#     变异＝python_child_env_prefix 去掉标记 ⇒ 输出变 FNS_ORCHESTRATION= 空值，本案红。
if(WIN32)
    file(WRITE "${OUT}/stubbin/python3.cmd"
         "@echo off\r\nif \"%1\"==\"-c\" (echo 1& exit /b 0)\r\n"
         "echo stub-python: FNS_ORCHESTRATION=%FNS_ORCHESTRATION% 1>&2\r\nexit /b 1\r\n")
else()
    file(WRITE "${OUT}/stubbin/python3" [==[#!/bin/sh
if [ "$1" = -c ]; then echo 1; exit 0; fi
echo "stub-python: FNS_ORCHESTRATION=${FNS_ORCHESTRATION:-absent}" 1>&2
exit 1
]==])
    execute_process(COMMAND chmod +x "${OUT}/stubbin/python3")
endif()
make_project(pystub "${PUB64}")
seed_state(pystub 3 "plan,build,package,sign(binary)" 1)
chain_run(NAME pystub GH gh-py TAGS tags-main EXPECT_CODE "stub-python: FNS_ORCHESTRATION=1"
    OUT py_out)
if(WIN32)
    file(REMOVE "${OUT}/stubbin/python3.cmd")
else()
    file(REMOVE "${OUT}/stubbin/python3")
endif()

# 3) 幂等续跑：同一命令重跑＝全阶段跳过、零新远端写、status 复查通过。
chain_run(NAME chain GH gh-main TAGS tags-main EXPECT_ZERO ARGS --yes OUT rerun_out)
foreach(marker "续传: 跳过已完成" "upload-assets\\] 已完成，跳过（幂等续传）" "status 结论: 全列通过")
    if(NOT rerun_out MATCHES "${marker}")
        message(FATAL_ERROR "重跑缺少幂等标记: ${marker}")
    endif()
endforeach()
journal_lines(gh-main j3)
if(NOT j3 EQUAL j2)
    message(FATAL_ERROR "重跑产生了新的远端写（${j2} -> ${j3}）: ${rerun_out}")
endif()

# 4) digest 判等＋tag/发布幂等：状态表只到 verify，远端已有同内容 4 项＝全跳过、新上传 0。
make_project(chain_skip "${PUB64}")
file(MAKE_DIRECTORY "${OUT}/chain_skip/.fns-release/9.9.9")
file(COPY "${OUT}/chain/.fns-release/9.9.9/assets"
          "${OUT}/chain/.fns-release/9.9.9/manifests"
     DESTINATION "${OUT}/chain_skip/.fns-release/9.9.9")
seed_state(chain_skip 3 "plan,build,package,sign(binary),manifest,sign(manifest),verify" 0)
# 判等前置夹具完整性断言＝本地件与桩内已存件必须逐字节同（判据分诊：此断言绿而 CLI 报冲突＝红在
# 判等/摘要侧；此断言红＝红在夹具复制侧）。
foreach(pair "assets/stub-macos-9.9.9.zip" "assets/stub-linux-9.9.9.zip"
               "manifests/manifest-feed.json" "manifests/manifest-feed.payload.json")
    string(REPLACE "/" ";" segs "${pair}")
    list(GET segs 0 sub)
    list(GET segs 1 leaf)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E md5sum "${OUT}/gh-main/assets/${leaf}"
                    OUTPUT_VARIABLE stored OUTPUT_STRIP_TRAILING_WHITESPACE
                    RESULT_VARIABLE stored_rc ERROR_QUIET)
    string(REGEX REPLACE "^([0-9a-f]+).*$" "\\1" stored_h "${stored}")
    if(NOT stored_rc EQUAL 0 OR stored_h STREQUAL "")
        message(FATAL_ERROR "桩内已存件缺失或不可读（${leaf}）: rc=${stored_rc}")
    endif()
    foreach(dir "${OUT}/chain/.fns-release/9.9.9/${sub}"
                "${OUT}/chain_skip/.fns-release/9.9.9/${sub}")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E md5sum "${dir}/${leaf}"
                        OUTPUT_VARIABLE sum OUTPUT_STRIP_TRAILING_WHITESPACE
                        RESULT_VARIABLE sum_rc ERROR_QUIET)
        string(REGEX REPLACE "^([0-9a-f]+).*$" "\\1" sum_h "${sum}")
        if(NOT sum_rc EQUAL 0 OR sum_h STREQUAL "" OR NOT sum_h STREQUAL stored_h)
            message(FATAL_ERROR "夹具复制与桩内已存件不一致（${leaf} vs ${dir}）: "
                                "local=${sum_h} stub=${stored_h}")
        endif()
    endforeach()
endforeach()
chain_run(NAME chain_skip GH gh-main TAGS tags-main EXPECT_ZERO ARGS --yes OUT skip_out)
string(REGEX MATCHALL "同内容跳过（digest 判等）" skips "${skip_out}")
list(LENGTH skips skip_count)
if(NOT skip_count EQUAL 4)
    message(FATAL_ERROR "digest 判等跳过数＝${skip_count}，预期 4: ${skip_out}")
endif()
foreach(marker "新上传 0 项（远端原有 4 项）" "tag: v9\\.9\\.9 已在远端，跳过（幂等）"
               "publish-release: 已是发布态，跳过（幂等）")
    if(NOT skip_out MATCHES "${marker}")
        message(FATAL_ERROR "全幂等重跑缺少标记: ${marker}")
    endif()
endforeach()
journal_lines(gh-main j4)
if(NOT j4 EQUAL j2)
    message(FATAL_ERROR "判等跳过路径仍有远端写（${j2} -> ${j4}）: ${skip_out}")
endif()

# 4b) 远端 digest 不可解析＝必须报工具链故障，不得伪装成半发布冲突（判等只认 sha256: 前缀）。
#     判例＝CI windows 桩 Get-FileHash 抛错，错误记录串被当成摘要读，红看起来像内容冲突。
file(MAKE_DIRECTORY "${OUT}/gh-bad")
file(COPY "${OUT}/gh-main/assets" DESTINATION "${OUT}/gh-bad")
file(TOUCH "${OUT}/gh-bad/exists")
if(EXISTS "${OUT}/gh-main/journal.log")
    file(COPY "${OUT}/gh-main/journal.log" DESTINATION "${OUT}/gh-bad")
endif()
journal_lines(gh-bad j4b0)
make_project(chain_bad "${PUB64}")
file(MAKE_DIRECTORY "${OUT}/chain_bad/.fns-release/9.9.9")
file(COPY "${OUT}/chain/.fns-release/9.9.9/assets"
          "${OUT}/chain/.fns-release/9.9.9/manifests"
     DESTINATION "${OUT}/chain_bad/.fns-release/9.9.9")
seed_state(chain_bad 3 "plan,build,package,sign(binary),manifest,sign(manifest),verify" 0)
set(ENV{GH_STUB_BAD_DIGEST} "1")
chain_run(NAME chain_bad GH gh-bad TAGS tags-main EXPECT_CODE "远端 digest 格式无法解析"
    ARGS --yes OUT bad_out)
unset(ENV{GH_STUB_BAD_DIGEST})
if(bad_out MATCHES "半发布冲突")
    message(FATAL_ERROR "不可解析的 digest 被读成内容不同＝伪装成半发布冲突: ${bad_out}")
endif()
journal_lines(gh-bad j4b)
if(NOT j4b EQUAL j4b0)
    message(FATAL_ERROR "判等失败路径产生了远端写（${j4b0} -> ${j4b}）: ${bad_out}")
endif()

# 5) 半发布冲突：同名异内容＝停手不覆盖（§4），且远端原件字节保持不变。
file(MAKE_DIRECTORY "${OUT}/gh-conf")
file(COPY "${OUT}/gh-main/assets" DESTINATION "${OUT}/gh-conf")
if(EXISTS "${OUT}/gh-main/journal.log")
    file(COPY "${OUT}/gh-main/journal.log" DESTINATION "${OUT}/gh-conf")
endif()
file(TOUCH "${OUT}/gh-conf/exists")
file(APPEND "${OUT}/gh-conf/assets/stub-linux-9.9.9.zip" "REMOTE-ONLY-BYTES\n")
make_project(chain_conf "${PUB64}")
file(MAKE_DIRECTORY "${OUT}/chain_conf/.fns-release/9.9.9")
file(COPY "${OUT}/chain/.fns-release/9.9.9/assets"
          "${OUT}/chain/.fns-release/9.9.9/manifests"
     DESTINATION "${OUT}/chain_conf/.fns-release/9.9.9")
seed_state(chain_conf 3 "plan,build,package,sign(binary),manifest,sign(manifest),verify" 0)
chain_run(NAME chain_conf GH gh-conf TAGS tags-main EXPECT_CODE "远端已有 stub-linux-9\\.9\\.9\\.zip 且内容不同＝半发布冲突（§4：不覆盖，停手）"
    ARGS --yes OUT conf_out)
file(READ "${OUT}/gh-conf/assets/stub-linux-9.9.9.zip" remote_bytes)
if(NOT remote_bytes MATCHES "REMOTE-ONLY-BYTES")
    message(FATAL_ERROR "停手后远端文件被覆盖＝§4 不覆盖判据失效")
endif()
if(NOT conf_out MATCHES "停在 upload-assets")
    message(FATAL_ERROR "冲突停手未落状态表续跑提示: ${conf_out}")
endif()

# 6) 未签禁传硬断言：payload 在、信封全删＋状态表谎报 sign(manifest) 已完成＝verify 现场红停。
make_project(chain_zero "${PUB64}")
file(MAKE_DIRECTORY "${OUT}/chain_zero/.fns-release/9.9.9")
file(COPY "${OUT}/chain/.fns-release/9.9.9/assets"
          "${OUT}/chain/.fns-release/9.9.9/manifests"
     DESTINATION "${OUT}/chain_zero/.fns-release/9.9.9")
file(REMOVE "${OUT}/chain_zero/.fns-release/9.9.9/manifests/manifest-feed.json")
seed_state(chain_zero 3 "plan,build,package,sign(binary),manifest,sign(manifest)" 0)
chain_run(NAME chain_zero GH gh-zero TAGS tags-zero EXPECT_CODE "零信封＝未签禁传（§4 硬断言），上传阶段不可达"
    ARGS --yes OUT zero_out)
journal_lines(gh-zero j6)
if(NOT j6 EQUAL 0)
    message(FATAL_ERROR "未签清单仍走了上传（§4 硬断言失效）: ${zero_out}")
endif()
if(NOT zero_out MATCHES "停在 verify")
    message(FATAL_ERROR "未签停手未落状态表: ${zero_out}")
endif()

# 7) 公钥不符＝红列不上传（§5.5 单公钥钉扎），真件验签拒掉私钥对应的另一套公钥。
make_project(chain_pub "${WRONG64}")
seed_state(chain_pub 3 "plan,build,package" 1)
chain_run(NAME chain_pub GH gh-pub TAGS tags-pub EXPECT_CODE "公钥重验签不通过（红，不上传）"
    ARGS --yes OUT pub_out)
journal_lines(gh-pub j7)
if(NOT j7 EQUAL 0)
    message(FATAL_ERROR "验签红列仍发生远端写: ${pub_out}")
endif()

# 8) 码页敌意环境＝父进程带 PYTHONIOENCODING=cp1252（Windows hosted runner 默认码页真形，
#    gen_release_manifest.py 的中文 warning 在其中会 UnicodeEncodeError 退 1＝manifest 阶段崩链，
#    CI@3e33c58 windows 实锚判例）。产品侧 spawn 钉 utf-8⇒同一夹具必须全链绿。
make_project(chain_enc "${PUB64}")
seed_state(chain_enc 3 "plan,build,package" 1)
file(WRITE "${OUT}/tags-enc" "v1.0.0\nv2.0.0\n")
set(ENV{PYTHONIOENCODING} cp1252)
chain_run(NAME chain_enc GH gh-enc TAGS tags-enc EXPECT_ZERO ARGS --yes OUT enc_out)
unset(ENV{PYTHONIOENCODING})
if(NOT enc_out MATCHES "manifest\\] 完成")
    message(FATAL_ERROR "敌意码页下清单阶段未走通: ${enc_out}")
endif()
journal_lines(gh-enc j8)
if(NOT j8 EQUAL 7)
    message(FATAL_ERROR "敌意码页全链远端写数＝${j8}，预期 7: ${enc_out}")
endif()

# 9) #24 端到端黄列：pwsh 不在 PATH 时，签名凭据在位必须出声（旧形只认 PFX⇒只配 ATS 的静默漏签）。
#    可达性＝platform_token() 是编译期令牌（cli_common.cpp）＋该分支在 windows 令牌下才走
#    ⇒ mac/linux 面上这段代码永不可达，故意不写跨平台断言（那会是永绿用例）。子用例只挂在既有
#    cli_release_exec 里（ctest 用例数各平台相同，注册面看不出差异），绿/红账须在 Windows 面收。
#    PATH 收缩判据＝stubbin＋System32＋WindowsPowerShell\v1.0（gh/git 桩是 .cmd→powershell 5.1，必须留）
#    ＋SystemRoot；只剔含 pwsh 的 PowerShell 7 目录。收缩后 manifest 阶段找不到 python＝链在
#    sign(binary) 之后才崩，故本用例只数 stdout 标记、不看退出码。
if(WIN32)
    set(saved_path "$ENV{PATH}")
    set(ENV{PATH}
        "${OUT}/stubbin;$ENV{SystemRoot}\\System32;$ENV{SystemRoot}\\System32\\WindowsPowerShell\\v1.0;$ENV{SystemRoot}")
    # 用例前提自检＝收缩后的 PATH 里确实没有 pwsh。探针为真则整个用例验不到任何行为＝直接红，
    # 不允许「因为 pwsh 其实在 PATH 所以两案都没打印」这种假绿。
    execute_process(COMMAND where pwsh RESULT_VARIABLE pwsh_probe OUTPUT_QUIET ERROR_QUIET)
    if(pwsh_probe EQUAL 0)
        set(ENV{PATH} "${saved_path}")
        message(FATAL_ERROR "PATH 收缩后仍解析到 pwsh＝用例前提不成立（黄列分支不会被走到）")
    endif()

    # 9a) 正向锚（本 issue 报的静默案）＝ATS 三件套齐、无 PFX ⇒ stdout 含 #24 黄列文案。
    #     变异＝判定式退回「只认 FNS_SIGN_PFX_BASE64」时此案必红。
    make_project(chain_ats "${PUB64}")
    seed_state(chain_ats 3 "plan,build,package" 1)
    unset(ENV{FNS_SIGN_PFX_BASE64})
    unset(ENV{FNS_SIGN_PFX_PASSWORD})
    set(ENV{FNS_ATS_ENDPOINT} "https://ats.stub.example")
    set(ENV{FNS_ATS_ACCOUNT} "stub-account")
    set(ENV{FNS_ATS_PROFILE} "stub-profile")
    chain_run(NAME chain_ats GH gh-ats TAGS tags-ats EXPECT_ANY OUT ats_out)
    if(NOT ats_out MATCHES "黄列（有签名凭据 PFX/ATS 但 pwsh 不在 PATH）")
        set(ENV{PATH} "${saved_path}")
        message(FATAL_ERROR "ATS 凭据＋缺 pwsh 未出黄列＝配了凭据没生效还不知道（#24 旧形）: ${ats_out}")
    endif()
    # 同案反向锚＝没绕去跑 pwsh 分支（跑了就会回显 authenticode 状态行）。
    if(ats_out MATCHES "windows authenticode")
        set(ENV{PATH} "${saved_path}")
        message(FATAL_ERROR "缺 pwsh 却走了 authenticode 分支＝PATH 收缩未生效: ${ats_out}")
    endif()
    # 黄列降级＝可降级阶段，链继续但零远端写（§5.3 口径：黄列不是停手，也不是写操作的入口）。
    journal_lines(gh-ats j9a)
    if(NOT j9a EQUAL 0)
        set(ENV{PATH} "${saved_path}")
        message(FATAL_ERROR "黄列降级案出现远端写（预期 0）: ${j9a} 行: ${ats_out}")
    endif()

    # 9b) legacy 臂仍在＝只有 PFX（ATS 三件套缺位）同样出声，防改成「只认 ATS」。
    make_project(chain_pfx "${PUB64}")
    seed_state(chain_pfx 3 "plan,build,package" 1)
    unset(ENV{FNS_ATS_ENDPOINT})
    unset(ENV{FNS_ATS_ACCOUNT})
    unset(ENV{FNS_ATS_PROFILE})
    set(ENV{FNS_SIGN_PFX_BASE64} "TVpTVFVC")
    chain_run(NAME chain_pfx GH gh-pfx TAGS tags-pfx EXPECT_ANY OUT pfx_out)
    if(NOT pfx_out MATCHES "黄列（有签名凭据 PFX/ATS 但 pwsh 不在 PATH）")
        set(ENV{PATH} "${saved_path}")
        message(FATAL_ERROR "PFX-only 黄列丢失＝旧判据被改坏: ${pfx_out}")
    endif()

    # 9c) 负例控制（写进同一剧本）＝两套凭据都不在位 ⇒ 既无 #24 黄列也无 authenticode 行。
    #     两串同缺才说明「静默 return」是有意的 skipped(no-credential) 路径，而非用例没跑到位。
    make_project(chain_nocred "${PUB64}")
    seed_state(chain_nocred 3 "plan,build,package" 1)
    unset(ENV{FNS_SIGN_PFX_BASE64})
    unset(ENV{FNS_SIGN_PFX_PASSWORD})
    unset(ENV{FNS_ATS_ENDPOINT})
    unset(ENV{FNS_ATS_ACCOUNT})
    unset(ENV{FNS_ATS_PROFILE})
    chain_run(NAME chain_nocred GH gh-nocred TAGS tags-nocred EXPECT_ANY OUT nocred_out)
    if(nocred_out MATCHES "pwsh 不在 PATH")
        set(ENV{PATH} "${saved_path}")
        message(FATAL_ERROR "无凭据也出黄列＝告警无条件打印: ${nocred_out}")
    endif()
    # 阶段横幅在＝sign(binary) 确实跑过并被有意静默（可降级＋无凭据），不是夹具没跑到位。
    if(NOT nocred_out MATCHES "\\[sign\\(binary\\)\\]")
        set(ENV{PATH} "${saved_path}")
        message(FATAL_ERROR "无凭据案连 sign(binary) 阶段都没到＝夹具未生效: ${nocred_out}")
    endif()

    set(ENV{PATH} "${saved_path}")
endif()

# —— WP-11：keyless 执行链（trust_tier=simple 且无密钥引用＝清单不签名）。
# 10) 正向锚：sign(manifest) 如实跳过＋verify 走裸清单三件＋链停在交互门前（远端零写）。
make_keyless_project(chain_keyless)
seed_state(chain_keyless 3 "plan,build,package" 1)
chain_run(NAME chain_keyless GH gh-keyless TAGS tags-keyless EXPECT_ANY OUT keyless_out)
if(NOT keyless_out MATCHES "sign\\(manifest\\): 跳过")
    message(FATAL_ERROR "keyless 未出声跳过 sign(manifest)＝阶段被静默吞掉: ${keyless_out}")
endif()
if(NOT keyless_out MATCHES "裸清单核过三件")
    message(FATAL_ERROR "keyless 未走裸清单核验＝verify 阶段没真跑（或错走了签名路）: ${keyless_out}")
endif()
# 反向锚 A＝没偷偷产出信封（"已生成" 是 sign(manifest) 的成功文案）。
if(keyless_out MATCHES "已生成")
    message(FATAL_ERROR "keyless 却生成了信封＝无密钥通道被绕过: ${keyless_out}")
endif()
# 反向锚 B＝没误用 high 档的两条文案（旧硬断言与验签文案都不该出现）。
if(keyless_out MATCHES "未签禁传|验签通过")
    message(FATAL_ERROR "keyless 撞进 high 档断言＝两档互串: ${keyless_out}")
endif()
# 门仍在远端写之前：未传 --yes＋非交互＝停手，journal 0 行。
journal_lines(gh-keyless j10)
if(NOT j10 EQUAL 0)
    message(FATAL_ERROR "keyless 案出现远端写（预期 0）: ${j10} 行: ${keyless_out}")
endif()
if(NOT keyless_out MATCHES "交互门")
    message(FATAL_ERROR "keyless 链未在门前停住＝夹具的 done 列表没生效: ${keyless_out}")
endif()

# 11) 残留信封反证：keyless 目录里已有 manifest-feed.json＝状态与产物矛盾，必须红在 verify，
#     且不得进上传门（这条钉住「裸清单通道不吞下别档的残留」）。
make_keyless_project(chain_keyres)
seed_state(chain_keyres 3 "plan,build,package" 1)
file(WRITE "${OUT}/chain_keyres/.fns-release/9.9.9/manifests/manifest-feed.json"
     "{\"signature\":\"stale\",\"payload\":{}}\n")
chain_run(NAME chain_keyres GH gh-keyres TAGS tags-keyres EXPECT_ANY OUT keyres_out)
if(NOT keyres_out MATCHES "keyless 通道却有")
    message(FATAL_ERROR "残留信封未被拦＝红在别处或干脆假绿: ${keyres_out}")
endif()
if(keyres_out MATCHES "确认上传并发布|裸清单核过三件")
    message(FATAL_ERROR "verify 红后仍走到上传门或误判通过＝停手顺序被改坏: ${keyres_out}")
endif()
journal_lines(gh-keyres j11)
if(NOT j11 EQUAL 0)
    message(FATAL_ERROR "残留信封案出现远端写（预期 0）: ${j11} 行")
endif()

# 12/13) keyless 裸清单的两格红因各自独立（done 含 manifest,sign(manifest)＝直接用植入清单，
#        绕开生成器，才能把 version／地址单独钉坏）。
function(seed_raw_payload name json)
    file(WRITE "${OUT}/${name}/.fns-release/9.9.9/manifests/manifest-feed.payload.json" "${json}\n")
endfunction()
set(PAY_OK "{\"version\":\"9.9.9\",\"channel\":\"stable\",\"files\":[{\"url\":\"https://github.com/fns-test/stub/releases/download/v9.9.9/stub-macos-9.9.9.zip\"}]}")
set(PAY_BADVER "{\"version\":\"8.8.8\",\"channel\":\"stable\",\"files\":[{\"url\":\"https://github.com/fns-test/stub/releases/download/v9.9.9/stub-macos-9.9.9.zip\"}]}")
set(PAY_HTTP "{\"version\":\"9.9.9\",\"channel\":\"stable\",\"files\":[{\"url\":\"http://github.com/fns-test/stub/releases/download/v9.9.9/stub-macos-9.9.9.zip\"}]}")

make_keyless_project(chain_kbadv)
seed_state(chain_kbadv 3 "plan,build,package,manifest,sign(manifest)" 1)
seed_raw_payload(chain_kbadv "${PAY_BADVER}")
chain_run(NAME chain_kbadv GH gh-kbadv TAGS tags-kbadv EXPECT_ANY OUT kbadv_out)
if(NOT kbadv_out MATCHES "与 tag version=9\\.9\\.9 不一致（红，Q2）")
    message(FATAL_ERROR "keyless 未拦下清单/tag 版本不一致＝Q2 门失效: ${kbadv_out}")
endif()
if(kbadv_out MATCHES "裸清单核过三件|确认上传并发布")
    message(FATAL_ERROR "version 红后仍放行＝停手顺序被改坏: ${kbadv_out}")
endif()
journal_lines(gh-kbadv j12)
if(NOT j12 EQUAL 0)
    message(FATAL_ERROR "version 红案出现远端写（预期 0）: ${j12} 行")
endif()

make_keyless_project(chain_khttp)
seed_state(chain_khttp 3 "plan,build,package,manifest,sign(manifest)" 1)
seed_raw_payload(chain_khttp "${PAY_HTTP}")
chain_run(NAME chain_khttp GH gh-khttp TAGS tags-khttp EXPECT_ANY OUT khttp_out)
if(NOT khttp_out MATCHES "产物地址不是 https")
    message(FATAL_ERROR "keyless 未拦下 http 产物地址＝客户端 Simple 档必红而发布侧绿: ${khttp_out}")
endif()
if(khttp_out MATCHES "裸清单核过三件|确认上传并发布")
    message(FATAL_ERROR "http 红后仍放行: ${khttp_out}")
endif()
journal_lines(gh-khttp j13)
if(NOT j13 EQUAL 0)
    message(FATAL_ERROR "http 红案出现远端写（预期 0）: ${j13} 行")
endif()

# 14) 同形正向对照：version 一致＋全 https 的植入清单必须过 verify（钉住 12/13 的红因是值而非路径）。
make_keyless_project(chain_kok)
seed_state(chain_kok 3 "plan,build,package,manifest,sign(manifest)" 1)
seed_raw_payload(chain_kok "${PAY_OK}")
chain_run(NAME chain_kok GH gh-kok TAGS tags-kok EXPECT_ANY OUT kok_out)
if(NOT kok_out MATCHES "裸清单核过三件")
    message(FATAL_ERROR "合格裸清单未过 verify＝12/13 的红不是值差异: ${kok_out}")
endif()
if(NOT kok_out MATCHES "交互门")
    message(FATAL_ERROR "合格裸清单未在门前停住: ${kok_out}")
endif()
journal_lines(gh-kok j14)
if(NOT j14 EQUAL 0)
    message(FATAL_ERROR "正向对照出现远端写（预期 0）: ${j14} 行")
endif()

message(STATUS "test_cli_release_exec: all cases passed")
