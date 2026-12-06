# RSS 口径分界的同机实测：`phys_footprint` 与 `resident_size` 分离在哪

问题：§2.5（修前 `resident_size`）长跑 RSS 带位 49968–81088 KiB，§2.5.1（修后
`phys_footprint`）为 22833–31617 KiB。`phys_footprint` 定义上「含压缩＋换出」，常被读成
`≥ resident_size`，为何修后读数反而更低？

答（实测）：两通道的分离面不是压缩页，而是**干净（file-backed）驻留页**——`resident_size`
计入、`phys_footprint` 不计入。宿主档（真 WKWebView ＋ 大量 dylib／WebContent 映射）在旧口径下
含一大块干净映射页。

## 命令与原文

```
mkfile 64m /tmp/fns-L5-cleanfile.bin
clang -O1 -o /tmp/fns-L5-footprint-probe /tmp/fns-L5-footprint-probe.c
/tmp/fns-L5-footprint-probe
```

源码原件（内联存档；本机 `clang -O1` 编译通过）：

```c
#include <fcntl.h>
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static void snap(const char *tag) {
    task_basic_info_data_t bi;
    mach_msg_type_number_t n = TASK_BASIC_INFO_COUNT;
    task_info(mach_task_self(), TASK_BASIC_INFO, (task_info_t) &bi, &n);
    task_vm_info_data_t vi;
    n = TASK_VM_INFO_COUNT;
    task_info(mach_task_self(), TASK_VM_INFO, (task_info_t) &vi, &n);
    printf("%-16s resident_size=%7zu KiB  phys_footprint=%7zu KiB  (internal=%6zu compressed=%5zu)\n",
        tag, (size_t) bi.resident_size / 1024, (size_t) vi.phys_footprint / 1024,
        (size_t) vi.internal / 1024, (size_t) vi.compressed / 1024);
}

int main(void) {
    const size_t sz = 64u << 20;
    snap("baseline");
    int fd = open("/tmp/fns-L5-cleanfile.bin", O_RDONLY);
    if (fd < 0) { perror("open"); return 1; }
    char *fm = mmap(NULL, sz, PROT_READ, MAP_PRIVATE, fd, 0);
    if (fm == MAP_FAILED) { perror("mmap"); return 1; }
    volatile long acc = 0;
    for (size_t i = 0; i < sz; i += 4096) acc += fm[i];
    snap("clean-filemap");
    char *an = malloc(sz);
    if (!an) { perror("malloc"); return 1; }
    memset(an, 1, sz);
    volatile long acc2 = 0;
    for (size_t i = 0; i < sz; i += 4096) acc2 += an[i];
    snap("dirty-anon");
    fprintf(stderr, "anchor=%ld\n", acc + acc2);
    munmap(fm, sz);
    snap("after-munmap");
    (void) acc;
    return 0;
}
```

复现注记：本机 SDK 的 `task_vm_info_data_t` **没有 `swapped` 成员**（首版打印该字段＝
`error: no member named 'swapped' in 'struct task_vm_info'`，故去掉；换出量在此不判）。
本件已复算过：以本源码重编重跑，`clean-filemap` 与 `dirty-anon` 两行增量与下表逐通道同形
（绝对值随基线略移，`internal` 步长恒＝64 MiB 级）。

```
anchor=16384
baseline         resident_size=    992 KiB  phys_footprint=    752 KiB  (internal=   608 compressed=    0)
clean-filemap    resident_size=  66544 KiB  phys_footprint=    784 KiB  (internal=   608 compressed=    0)
dirty-anon       resident_size= 132096 KiB  phys_footprint=  66368 KiB  (internal= 66160 compressed=    0)
after-munmap     resident_size=  66560 KiB  phys_footprint=  66336 KiB  (internal= 66160 compressed=    0)
```

四步＝基线 → `mmap` 只读映射并逐 4 KiB 触发 64 MiB 文件页 → `malloc`＋`memset` 写脏 64 MiB
匿名页 → `munmap` 文件映射。`anchor` 行为读回屏障：首版无它时 `memset` 被 `-O1` 死写消除，
`dirty-anon` 两通道纹丝不动（`-O1` 下可复现的假阴性，故保留该行的 stderr 输出当反锚）。

## 读数

| 步骤 | `resident_size` 增量 | `phys_footprint` 增量 | `internal` 增量 |
| --- | ---: | ---: | ---: |
| 64 MiB 干净文件页 | **+65552 KiB** | +32 KiB | 0 |
| 64 MiB 脏匿名页 | +65552 KiB | **+65584 KiB** | +65552 KiB |
| 撤销文件映射 | −65536 KiB | −32 KiB | 0 |

⇒ 干净映射页只进 `resident_size`；脏匿名页两通道同进。故同一进程在修后口径下的读数**可以**远低于
修前口径，且不违反「`phys_footprint` 含压缩＋换出」的定义。

## 边界

- 本实验只证明**差值的成因与方向**，不把 §2.5 与 §2.5.1 的带位差做定量换算：修后探针不再留
  `resident_size` 副本，同刻双通道对照无档。
- 因此跨口径的 RSS 数值一律**不作基线比较、不作改善主张**（分界说明见 `bench/soak/README.md`
  字段表与 `docs/stability.md` §2.5.1）。
- 源码原件＝本文件上方代码块（`7bced33` 之后内联入库，不再依赖 `/tmp` 临时件）。
