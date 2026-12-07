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
file(WRITE "${OUT}/keyless-cap.txt" "${keyless_out}")
file(WRITE "${OUT}/keyless-journal-exists.txt" "$<0>")
if(EXISTS "${OUT}/gh-keyless/journal.log")
file(WRITE "${OUT}/keyless-journal-exists.txt" "YES")
else()
file(WRITE "${OUT}/keyless-journal-exists.txt" "NO")
endif()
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
file(WRITE "${OUT}/keyres-cap.txt" "${keyres_out}")
if(EXISTS "${OUT}/gh-keyres/journal.log")
file(WRITE "${OUT}/keyres-journal-exists.txt" "YES")
else()
file(WRITE "${OUT}/keyres-journal-exists.txt" "NO")
endif()
journal_lines(gh-keyres j11)
if(NOT j11 EQUAL 0)
    message(FATAL_ERROR "残留信封案出现远端写（预期 0）: ${j11} 行")
endif()