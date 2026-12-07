# 验证 fns release WP-B（#10）：[release] 解析、密钥引用口径（§5.1/§5.2）、dry-run
# 计划表与 Q1 标灰、参数纪律。全部只读本地判定，不触网（远端探测走真机轮）。
# 用法: cmake -DCLI=<fns 可执行文件> -DOUT=<临时目录> [-DROOT=<仓根，弃用提示节必需>] -P test_cli_release.cmake

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")

set(PUB64 "0000000000000000000000000000000000000000000000000000000000000000")
set(HEX128 "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef")

# §5.1 二次裁决（#10 §10.1）：`env:` 的值＝私钥**文件路径**，不再承载 128-hex 明文。
# 夹具私钥放 ${OUT}/keys，位于任何夹具项目目录之外（§5.2 项目锚点判定不触发）。
file(MAKE_DIRECTORY "${OUT}/keys")
file(WRITE "${OUT}/keys/rel.hex" "${HEX128}
")

# release_run(NAME x [EXPECT_ZERO] [EXPECT_CODE re] [ARGS ...] [ENVIRONMENT k=v] [OUT var])
function(release_run)
    cmake_parse_arguments(RR "EXPECT_ZERO" "NAME;EXPECT_CODE;OUT" "ARGS;ENVIRONMENT" ${ARGN})
    # execute_process 的 ENVIRONMENT＝CMake 4.4 新增（runner 3.28 报 unknown argument）；
    # 改为临时 set(ENV{})（子进程默认继承，3.x 可用），跑完 unset 还原（测试专用变量）。
    foreach(kv IN LISTS RR_ENVIRONMENT)
        string(FIND "${kv}" "=" eq_pos)
        math(EXPR val_at "${eq_pos} + 1")
        string(SUBSTRING "${kv}" 0 ${eq_pos} env_k)
        string(SUBSTRING "${kv}" ${val_at} -1 env_v)
        set(ENV{${env_k}} "${env_v}")
    endforeach()
    # 捕获口径＝OUTPUT_FILE ＋ file(READ)（同 test_cli_package）：Windows 上
    # execute_process 的 OUTPUT_VARIABLE 按系统 ANSI 码页转码——GBK 真机（12600K，chcp 936）
    # 实测本用例集在「标灰跳过」处恒不命中（产品字节为 UTF-8，e69caa…，经变量路径被重编码），
    # 而 windows-2022 runner（ACP 437）侥幸通过＝码页相关，不可依赖。文件中转免转码。
    file(WRITE "${OUT}/.cap-out" "")
    file(WRITE "${OUT}/.cap-err" "")
    execute_process(
        COMMAND "${CLI}" release ${RR_ARGS} --dir "${OUT}/${RR_NAME}"
        RESULT_VARIABLE result
        OUTPUT_FILE "${OUT}/.cap-out"
        ERROR_FILE "${OUT}/.cap-err")
    foreach(kv IN LISTS RR_ENVIRONMENT)
        string(FIND "${kv}" "=" eq_pos)
        string(SUBSTRING "${kv}" 0 ${eq_pos} env_k)
        unset(ENV{${env_k}})
    endforeach()
    file(READ "${OUT}/.cap-out" output)
    file(READ "${OUT}/.cap-err" error)
    set(all "${output}${error}")
    string(REPLACE "\n" " | " all "${all}")
    if(RR_EXPECT_ZERO)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "[${RR_NAME}] exit ${result} != 0: ${all}")
        endif()
    else()
        if(result EQUAL 0)
            message(FATAL_ERROR "[${RR_NAME}] expected failure but exit 0: ${all}")
        endif()
    endif()
    if(DEFINED RR_EXPECT_CODE AND NOT all MATCHES "${RR_EXPECT_CODE}")
        message(FATAL_ERROR "[${RR_NAME}] output lacks marker /${RR_EXPECT_CODE}/: ${all}")
    endif()
    set(${RR_OUT} "${all}" PARENT_SCOPE)
endfunction()

function(write_fixture dir_name toml_body)
    file(MAKE_DIRECTORY "${OUT}/${dir_name}")
    file(WRITE "${OUT}/${dir_name}/Fenestra.toml" "${toml_body}")
endfunction()

# 1) 缺 [release] 段：invalid＋修复字段清单（§3 不猜默认）。
write_fixture(no_release "[app]\nname = \"x\"\nversion = \"1.0.0\"\n")
release_run(NAME no_release EXPECT_CODE "\\[release\\]" ARGS --dry-run)

# 2) 合法 [release]＋[app] version→tag 推导；引号值尾注释同源生效（e065073 判例：
#    channel 若没剥尾注释则值非法，exit 0 本身即同源证明）。
write_fixture(good "
[app]
name = \"good\"
version = \"9.9.9\"

[release]
targets = [\"zip\", \"dmg\", \"nsis\", \"msi\", \"deb\", \"appimage\"]  # Q1 平台裁剪
channel = \"stable\"   # 尾注释必须被剥掉
secret_key_ref = \"env:FNS_TEST_RELEASE_KEY\"
public_key = \"${PUB64}\"  # 尾注释若不剥，64-hex 长度校验必红＝同源变异判据
tag_prefix = \"v\"
")
release_run(NAME good EXPECT_ZERO EXPECT_CODE "env:FNS_TEST_RELEASE_KEY"
    ARGS --dry-run ENVIRONMENT "FNS_TEST_RELEASE_KEY=${OUT}/keys/rel.hex" OUT dry_out)
if(NOT dry_out MATCHES "v9\\.9\\.9")
    message(FATAL_ERROR "tag 未按 <prefix><version> 推导: ${dry_out}")
endif()
if(NOT dry_out MATCHES "可用（路径）")
    message(FATAL_ERROR "env 路径引用未判为可用（§5.1 白名单）: ${dry_out}")
endif()

# 3) Q1 标灰（按平台断言 skipped 与 planned 并存）。
if(APPLE)
    set(SKIP_HINT "nsis")
    set(KEEP_HINT "dmg")
elseif(WIN32)
    set(SKIP_HINT "dmg")
    set(KEEP_HINT "nsis")
else()
    set(SKIP_HINT "dmg")
    set(KEEP_HINT "appimage")
endif()
foreach(hint_target "${SKIP_HINT}" "${KEEP_HINT}")
    if(NOT dry_out MATCHES "target ${hint_target}: ")
        message(FATAL_ERROR "缺少 target ${hint_target} 行: ${dry_out}")
    endif()
endforeach()
string(FIND "${dry_out}" "标灰跳过" skip_at)
if(skip_at LESS 0)
    message(FATAL_ERROR "Q1 标灰未出现（应含 ${SKIP_HINT}）: ${dry_out}")
endif()
string(FIND "${dry_out}" "计划产出" plan_at)
if(plan_at LESS 0)
    message(FATAL_ERROR "planned 标注未出现（应含 ${KEEP_HINT}）: ${dry_out}")
endif()

# 4) env 未设置：dry-run 仍 0（探测只报告不终止），行内标未设置。
release_run(NAME good EXPECT_ZERO EXPECT_CODE "未设置"
    ARGS --dry-run ENVIRONMENT "FNS_TEST_RELEASE_KEY=")

# 5) 前缀白名单（§5.1 二次裁决）：不带 env:/file: 者一律拒——**与值形状无关**。
#    5a＝原黑名单判例面（128-hex 明文）仍拒；5b＝非 hex 的普通串同样拒（形状黑名单已删，
#    若实现回退成「只拦 hex」，5b 会exit 0 而红）。
write_fixture(inline_key "[app]\nversion = \"1.0.0\"\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"${HEX128}\"\npublic_key = \"${PUB64}\"\n")
release_run(NAME inline_key EXPECT_CODE "白名单" ARGS --dry-run)
write_fixture(noprefix_ref "[app]\nversion = \"1.0.0\"\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"keys/rel.hex\"\npublic_key = \"${PUB64}\"\n")
release_run(NAME noprefix_ref EXPECT_CODE "白名单" ARGS --dry-run)
# 5c）预留前缀（keychain: 已从文法移除）＝同一白名单拒。
write_fixture(keychain_ref "[app]\nversion = \"1.0.0\"\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"keychain:fns/sign\"\npublic_key = \"${PUB64}\"\n")
release_run(NAME keychain_ref EXPECT_CODE "白名单" ARGS --dry-run)
# 5d）env: 的值若是 128-hex 明文而非路径＝kMissing（文件不存在），不再被当成直接值放行。
write_fixture(env_hex "[app]\nversion = \"1.0.0\"\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"env:FNS_TEST_RELEASE_KEY\"\npublic_key = \"${PUB64}\"\n")
release_run(NAME env_hex EXPECT_ZERO EXPECT_CODE "不存在"
    ARGS --dry-run ENVIRONMENT "FNS_TEST_RELEASE_KEY=${HEX128}")

# 6) 项目目录内私钥门禁（§5.2 二次裁决：锚点硬编码＝项目目录，不调 git）。
write_fixture(inrepo_key "[app]\nversion = \"1.0.0\"\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"file:keys/inside.hex\"\npublic_key = \"${PUB64}\"\n")
file(MAKE_DIRECTORY "${OUT}/inrepo_key/keys")
file(WRITE "${OUT}/inrepo_key/keys/inside.hex" "${HEX128}\n")
release_run(NAME inrepo_key EXPECT_CODE "防泄漏门禁" ARGS --dry-run)
# 6b）.gitignore 兜底放行：同一位置只要被项目 .gitignore 覆盖即 kFileOk（dry-run 0 ＋ 可用）。
write_fixture(ign_key "[app]\nversion = \"1.0.0\"\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"file:keys/inside.key.hex\"\npublic_key = \"${PUB64}\"\n")
file(MAKE_DIRECTORY "${OUT}/ign_key/keys")
file(WRITE "${OUT}/ign_key/keys/inside.key.hex" "${HEX128}\n")
file(WRITE "${OUT}/ign_key/.gitignore" "build/\n*.key.hex\n")
release_run(NAME ign_key EXPECT_ZERO EXPECT_CODE "兜底放行" ARGS --dry-run)
# 6c）取反规则最后命中者胜出（git 语义）：`!inside.key.hex` 覆盖回不入库者＝门禁仍红。
write_fixture(neg_key "[app]\nversion = \"1.0.0\"\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"file:keys/inside.key.hex\"\npublic_key = \"${PUB64}\"\n")
file(MAKE_DIRECTORY "${OUT}/neg_key/keys")
file(WRITE "${OUT}/neg_key/keys/inside.key.hex" "${HEX128}\n")
file(WRITE "${OUT}/neg_key/.gitignore" "*.key.hex\n!inside.key.hex\n")
release_run(NAME neg_key EXPECT_CODE "防泄漏门禁" ARGS --dry-run)

# 7) 未知 target／未知键／public_key 非 64-hex：逐条报错。
write_fixture(bad_target "[release]\ntargets = [\"zip\", \"msix\"]\nchannel = \"s\"\nsecret_key_ref = \"env:NOPE\"\npublic_key = \"${PUB64}\"\n")
release_run(NAME bad_target EXPECT_CODE "release.targets" ARGS --dry-run)
write_fixture(bad_key "[release]\ntargets = [\"zip\"]\nchannel = \"s\"\nsecret_key_ref = \"env:NOPE\"\npublic_key = \"abc\"\n")
release_run(NAME bad_key EXPECT_CODE "64-hex" ARGS --dry-run)
write_fixture(bad_unknown "[release]\ntargets = [\"zip\"]\nfoo = 1\nchannel = \"s\"\nsecret_key_ref = \"env:NOPE\"\npublic_key = \"${PUB64}\"\n")
release_run(NAME bad_unknown EXPECT_CODE "release.foo" ARGS --dry-run)

# 8) 同源互引：[release] 之后 [[package.resources]]/[[shell.allowed]] 的键不得被
#    当成 release 未知键（段切换纪律，同 parse_list 判例面）。
write_fixture(mixed "
[app]
version = \"0.3.0\"
[release]
targets = [\"zip\"]
channel = \"stable\"
secret_key_ref = \"env:FNS_TEST_RELEASE_KEY\"
public_key = \"${PUB64}\"
[[package.resources]]
src = \"tools/foo\"
dest = \"bin/foo\"  # 注释
[[shell.allowed]]
name = \"git\"
args = [\"log\", \"-1\", \"--format=%h\"]
")
release_run(NAME mixed EXPECT_ZERO
    ARGS --dry-run ENVIRONMENT "FNS_TEST_RELEASE_KEY=${OUT}/keys/rel.hex")

# 9) 执行链前置件自检（WP-D）：链已接线，但必需要件缺失＝装配期停（零远端写、零目录创建）。
#    标记取 ASCII（fns-sign）＝码页无关；断言口径＝先签名字节，故与 gh/私钥是否在位无关。
write_fixture(exec_pre "
[app]
name = \"pre\"
version = \"9.9.9\"
[release]
targets = [\"zip\"]
channel = \"stable\"
secret_key_ref = \"env:FNS_TEST_RELEASE_KEY\"
public_key = \"${PUB64}\"
github_repo = \"fns-test/stub\"
")
release_run(NAME exec_pre EXPECT_CODE "fns-sign" OUT pre_out
    ENVIRONMENT "FNS_TEST_RELEASE_KEY=${OUT}/keys/rel.hex" "FNS_SIGN_PATH=${OUT}/no-such-fns-sign")
if(EXISTS "${OUT}/exec_pre/.fns-release")
    message(FATAL_ERROR "前置件自检失败却已建状态目录＝停手太晚: ${pre_out}")
endif()

# 10) status：github_repo 非法形态先于任何网络/gh 依赖报错（确定性）。
write_fixture(bad_repo "[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"env:NOPE\"\npublic_key = \"${PUB64}\"\ngithub_repo = \"norepo\"\n")
release_run(NAME bad_repo EXPECT_CODE "github_repo" ARGS status)

# 11) #24 同源漂移＝dry-run 的 mac 公证判据必须与 scripts/notarize_macos.sh 的 env 分派同形
#     （三件套齐才许称「在位」）。旧形只查 APPLE_ID+PASSWORD，漏 TEAM_ID ⇒ 脚本其实不走 env 路，
#     dry-run 却说「env 凭据在位」＝配了凭据没生效还不知道（与 #24 报的黄列同形）。
#     该列在 C++ 侧是 `#if defined(__APPLE__)` 编译门 ⇒ 用例只在 mac 面注册（ubuntu 跑不到＝
#     故意不写成跨平台断言，那会是永绿用例）；绿/红账收在 CI unix (macos-latest) 与本机构建面。
if(APPLE)
    # 11a) 三件套齐＝在位，且不得再多嘴缺项。
    release_run(NAME good EXPECT_ZERO ARGS --dry-run
        ENVIRONMENT "FNS_TEST_RELEASE_KEY=${OUT}/keys/rel.hex"
                    "FNS_NOTARY_APPLE_ID=notary@example.com" "FNS_NOTARY_PASSWORD=app-pw"
                    "FNS_NOTARY_TEAM_ID=TEAM123456"
        EXPECT_CODE "mac 公证: env 凭据在位" OUT notary_full)
    if(notary_full MATCHES "env 凭据不完整")
        message(FATAL_ERROR "三件套齐仍报不完整＝判据反了: ${notary_full}")
    endif()

    # 11b) 缺一件（TEAM_ID 空值＝显式压掉环境里可能已有的值）＝必红锚点。
    #      变异＝helper 退回只查 APPLE_ID+PASSWORD 时，本案的「不得称在位」与「必须报缺项」双断言同红。
    release_run(NAME good EXPECT_ZERO ARGS --dry-run
        ENVIRONMENT "FNS_TEST_RELEASE_KEY=${OUT}/keys/rel.hex"
                    "FNS_NOTARY_APPLE_ID=notary@example.com" "FNS_NOTARY_PASSWORD=app-pw"
                    "FNS_NOTARY_TEAM_ID=" OUT notary_partial)
    if(notary_partial MATCHES "mac 公证: env 凭据在位")
        message(FATAL_ERROR "缺 FNS_NOTARY_TEAM_ID 仍称「env 凭据在位」＝与脚本分派不同形: ${notary_partial}")
    endif()
    if(NOT notary_partial MATCHES "env 凭据不完整（缺 FNS_NOTARY_TEAM_ID）＝脚本不走 env 路")
        message(FATAL_ERROR "部分在位未点名缺哪一项: ${notary_partial}")
    endif()
    if(notary_partial MATCHES "仅剩 keychain-profile")
        message(FATAL_ERROR "夹具未配 notarize_profile 却提示 profile 路: ${notary_partial}")
    endif()

    # 11c) 全缺＝旧措辞原样保留（反向锚：「不完整」点名不是无条件打印）。
    release_run(NAME good EXPECT_ZERO ARGS --dry-run
        ENVIRONMENT "FNS_TEST_RELEASE_KEY=${OUT}/keys/rel.hex"
                    "FNS_NOTARY_APPLE_ID=" "FNS_NOTARY_PASSWORD=" "FNS_NOTARY_TEAM_ID="
        EXPECT_CODE "skipped\\(no-credential\\) 预警" OUT notary_none)
    if(notary_none MATCHES "env 凭据不完整")
        message(FATAL_ERROR "一件都没配也点名缺项＝噪声: ${notary_none}")
    endif()

    # 11d) 部分在位＋声明了 notarize_profile＝点名缺项，同时如实说仅剩 profile 路（存在性未验）。
    write_fixture(prof_partial "[app]\nversion = \"9.9.9\"\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"env:FNS_TEST_RELEASE_KEY\"\npublic_key = \"${PUB64}\"\nnotarize_profile = \"fns-notary\"\n")
    release_run(NAME prof_partial EXPECT_ZERO ARGS --dry-run
        ENVIRONMENT "FNS_TEST_RELEASE_KEY=${OUT}/keys/rel.hex"
                    "FNS_NOTARY_APPLE_ID=notary@example.com" "FNS_NOTARY_PASSWORD=app-pw"
                    "FNS_NOTARY_TEAM_ID="
        EXPECT_CODE "env 凭据不完整（缺 FNS_NOTARY_TEAM_ID）＝脚本不走 env 路，仅剩 keychain-profile=fns-notary"
        OUT prof_partial_out)
    if(prof_partial_out MATCHES "mac 公证: env 凭据在位")
        message(FATAL_ERROR "部分在位＋profile 仍称在位: ${prof_partial_out}")
    endif()

    # 11e) 一件 env 都没配＋profile＝只报 profile 路，不出现「不完整」噪声。
    release_run(NAME prof_partial EXPECT_ZERO ARGS --dry-run
        ENVIRONMENT "FNS_TEST_RELEASE_KEY=${OUT}/keys/rel.hex"
                    "FNS_NOTARY_APPLE_ID=" "FNS_NOTARY_PASSWORD=" "FNS_NOTARY_TEAM_ID="
        EXPECT_CODE "keychain-profile=fns-notary（未验证 profile 存在性）" OUT prof_none_out)
    if(prof_none_out MATCHES "env 凭据不完整")
        message(FATAL_ERROR "全缺也点名缺项（profile 已在位）＝噪声: ${prof_none_out}")
    endif()
endif()

# 12) #10 WP-F 指引提示（脚本半边契约，WP-6 起措辞为 [notice]）：直接调用＝stderr 一条且含改法指向
#     fns release，stdout 零污染、退出码语义不变；FNS_ORCHESTRATION=1（CLI 调用形态）＝静默。
#     调用点半边（CLI 置标记）＝cli_release_exec 2a/2b 旁证。Windows ps1 面在 CI windows
#     runner 实测；mac 本面跑不到＝如实待收，不放永绿断言。
if(DEFINED ROOT)
    set(dep_scripts "${ROOT}/scripts")
    set(dep_dir "${OUT}/deprecation")
    file(MAKE_DIRECTORY "${dep_dir}/assets" "${dep_dir}/manifests" "${dep_dir}/appimage")
    file(WRITE "${dep_dir}/assets/Fenestra-9.9.9-macos-unsigned.zip" "dep-artifact\n")
    file(WRITE "${dep_dir}/plain.bin" "not-macho\n")

    # dep_probe(NAME x TOKEN? MARKED? COMMAND ...)：直调判据（捕获口径同 release_run＝文件中转免码页）。
    # TOKEN＝该入口的提示标记：旧发布入口 [deprecated]，v2 清单生成器 [notice]（WP-6 起它不是弃用件）。
    function(dep_probe)
        cmake_parse_arguments(DP "MARKED" "NAME;TOKEN" "COMMAND" ${ARGN})
        if("${DP_TOKEN}" STREQUAL "")  # 不加引号时未定义名会被当字面串比较＝默认永不生效
            set(DP_TOKEN "deprecated")
        endif()
        if(DP_MARKED)
            set(ENV{FNS_ORCHESTRATION} "1")
        else()
            unset(ENV{FNS_ORCHESTRATION})
        endif()
        execute_process(COMMAND ${DP_COMMAND}
            OUTPUT_FILE "${dep_dir}/${DP_NAME}.out"
            ERROR_FILE "${dep_dir}/${DP_NAME}.err"
            RESULT_VARIABLE dep_result)
        unset(ENV{FNS_ORCHESTRATION})
        file(READ "${dep_dir}/${DP_NAME}.out" dep_out)
        file(READ "${dep_dir}/${DP_NAME}.err" dep_err)
        if(NOT dep_result EQUAL 0)
            message(FATAL_ERROR "[dep:${DP_NAME}] exit ${dep_result} != 0: ${dep_err}")
        endif()
        if(dep_out MATCHES "\\[(deprecated|notice)\\]")
            message(FATAL_ERROR "[dep:${DP_NAME}] 提示混进 stdout＝既有 stdout 判据被污染: ${dep_out}")
        endif()
        if(DP_MARKED)
            if(dep_err MATCHES "\\[${DP_TOKEN}\\]")
                message(FATAL_ERROR "[dep:${DP_NAME}] FNS_ORCHESTRATION=1 仍出提示＝抑制契约破裂")
            endif()
        else()
            if(NOT dep_err MATCHES "\\[${DP_TOKEN}\\]")
                message(FATAL_ERROR "[dep:${DP_NAME}] 直接调用缺 [${DP_TOKEN}] 提示（stderr）: ${dep_err}")
            endif()
            if(NOT dep_err MATCHES "fns (release|package)")
                message(FATAL_ERROR "[dep:${DP_NAME}] 提示缺改法指向: ${dep_err}")
            endif()
        endif()
    endfunction()

    # 无凭据面压掉本机环境变量，防「本地配了凭据把探针当真签/真公证」。
    set(ENV{FNS_MACOS_SIGN_P12_BASE64} "")
    set(ENV{FNS_MACOS_SIGN_P12_PASSWORD} "")
    set(ENV{FNS_NOTARY_APPLE_ID} "")
    set(ENV{FNS_NOTARY_PASSWORD} "")
    set(ENV{FNS_NOTARY_TEAM_ID} "")
    set(ENV{FNS_SIGN_PFX_BASE64} "")
    set(ENV{FNS_SIGN_PFX_PASSWORD} "")
    set(ENV{FNS_ATS_ENDPOINT} "")
    set(ENV{FNS_ATS_ACCOUNT} "")
    set(ENV{FNS_ATS_PROFILE} "")

    find_program(DEP_PYTHON3 python3)
    if(DEP_PYTHON3)
        dep_probe(NAME gen TOKEN notice
            COMMAND "${DEP_PYTHON3}" "${dep_scripts}/gen_release_manifest.py"
            --assets "${dep_dir}/assets" --out-dir "${dep_dir}/manifests"
            --version 9.9.9 --release-seq 1 --channel stable
            --base-url "http://example.invalid/releases/download/v9.9.9" --notes "dep")
        dep_probe(MARKED NAME gen-m TOKEN notice COMMAND "${DEP_PYTHON3}"
            "${dep_scripts}/gen_release_manifest.py"
            --assets "${dep_dir}/assets" --out-dir "${dep_dir}/manifests"
            --version 9.9.9 --release-seq 1 --channel stable
            --base-url "http://example.invalid/releases/download/v9.9.9" --notes "dep")
        # 清单产出仍生成（提示不影响功能）＝stdout 判据通道非空的反向证明。
        file(GLOB dep_manifests "${dep_dir}/manifests/manifest-feed.payload.json")
        if(NOT dep_manifests)
            message(FATAL_ERROR "[dep:gen] payload 未产出＝提示措辞改动伤了功能")
        endif()
    endif()
    if(APPLE)
        dep_probe(NAME sign-mac COMMAND bash "${dep_scripts}/sign_macos.sh"
            --path "${dep_dir}/plain.bin")
        dep_probe(MARKED NAME sign-mac-m COMMAND bash "${dep_scripts}/sign_macos.sh"
            --path "${dep_dir}/plain.bin")
        dep_probe(NAME notary COMMAND bash "${dep_scripts}/notarize_macos.sh"
            --artifact "${dep_dir}/assets/Fenestra-9.9.9-macos-unsigned.zip"
            --profile fns-dep-probe-absent)
        dep_probe(MARKED NAME notary-m COMMAND bash "${dep_scripts}/notarize_macos.sh"
            --artifact "${dep_dir}/assets/Fenestra-9.9.9-macos-unsigned.zip"
            --profile fns-dep-probe-absent)
    endif()
    if(UNIX AND NOT APPLE)
        dep_probe(NAME appimage COMMAND bash "${dep_scripts}/package_appimage.sh"
            --binary /bin/true --name depdemo --output "${dep_dir}/appimage" --stage-only)
        dep_probe(MARKED NAME appimage-m COMMAND bash "${dep_scripts}/package_appimage.sh"
            --binary /bin/true --name depdemo --output "${dep_dir}/appimage" --stage-only)
    endif()
    if(WIN32)
        find_program(DEP_PWSH pwsh)
        if(DEP_PWSH)
            dep_probe(NAME sign-win COMMAND "${DEP_PWSH}" -NoProfile -File
                "${dep_scripts}/sign_windows.ps1" -Path "${dep_dir}/plain.bin")
            dep_probe(MARKED NAME sign-win-m COMMAND "${DEP_PWSH}" -NoProfile -File
                "${dep_scripts}/sign_windows.ps1" -Path "${dep_dir}/plain.bin")
        endif()
    endif()
endif()

# —— WP-11（降维兼容第二阶②）：[release] trust_tier 两档。缺省＝high＝既有必填口径逐字不变；
#     simple 且未配 secret_key_ref＝keyless（清单不签名）。逐格都带反向锚，防「放宽」吃掉旧门。
#     夹具口径＝整段 toml 必须落进单个引号串：set(V "a" "b") 是列表＝串间插 ';'，
#     write_fixture 的多参同理＝第二个引号串被当额外 argv 丢弃（首轮两次实测各撞一种）。
set(tier_head "[app]\nname = \"x\"\nversion = \"9.9.9\"\n\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\ngithub_repo = \"fns-test/stub\"\n")

# 17a) keyless 正向锚：simple＋不配密钥/公钥 ⇒ dry-run 绿，且把通道如实出声。
set(tier_keyless_body "${tier_head}trust_tier = \"simple\"\n")
write_fixture(tier_keyless "${tier_keyless_body}")
release_run(NAME tier_keyless EXPECT_ZERO EXPECT_CODE "keyless" ARGS --dry-run)

# 17b) 反向锚＝不写 trust_tier 时少 public_key 仍红（新分支未放宽缺省档）。
write_fixture(tier_default "${tier_head}")
release_run(NAME tier_default EXPECT_CODE "public_key" ARGS --dry-run)

# 17c) 拼错的 tier 必须停手：静默回落 high＝把无凭据通道悄悄变成有凭据通道（大小写也算拼错）。
set(tier_bogus_body "${tier_head}secret_key_ref = \"env:FNS_UNUSED\"\npublic_key = \"${PUB64}\"\ntrust_tier = \"Simple\"\n")
write_fixture(tier_bogus "${tier_bogus_body}")
release_run(NAME tier_bogus EXPECT_CODE "trust_tier 取值非法" ARGS --dry-run)

# 17d) keyless 里 public_key 一旦给了就必须完整（半套配置＝通道身份不明，不猜）。
set(tier_half_body "${tier_head}trust_tier = \"simple\"\npublic_key = \"abcd\"\n")
write_fixture(tier_half "${tier_half_body}")
release_run(NAME tier_half EXPECT_CODE "64-hex" ARGS --dry-run)

# 17e) simple 但配了 secret_key_ref＝不降级：§5.1 私钥引用白名单照旧拦（内联明文仍红）。
set(tier_keyed_body "${tier_head}public_key = \"${PUB64}\"\ntrust_tier = \"simple\"\nsecret_key_ref = \"0x1111111111111111111111111111111111111111111111111111111111111111\"\n")
write_fixture(tier_keyed "${tier_keyed_body}")
release_run(NAME tier_keyed EXPECT_CODE "白名单" ARGS --dry-run)

message(STATUS "test_cli_release: all cases passed")
