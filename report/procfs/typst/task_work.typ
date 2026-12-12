#let work(
  doc
) = {
  [
= Ход работы

*Репозиторий с исходным кодом:* #link("https://github.com/NightSkumbry/xv6-os-labs/tree/lab-procfs")[https://github.com/NightSkumbry/xv6-os-labs/tree/lab-procfs].

== Виртуальное устройство, нумерация inode и интеграция с VFS

Для изоляции виртуальных файлов `/proc` от дисковой файловой системы `fs.img` в `kernel/param.h` выделены отдельное устройство `PROCDEV = 2` (в пару к `ROOTDEV = 1`) и базовый номер `inode` `PROC_INO_BASE = 0x8000`. В функции `fsinit()` (`kernel/fs.c`) добавлена страхующая проверка `sb.ninodes >= PROC_INO_BASE`, гарантирующая отсутствие пересечений даже при сравнении одних только номеров `st.ino`.

В `kernel/file.h` в `enum` типа дескриптора добавлен вариант `FD_PROC`, а в `struct file` — только два поля: `short proc_node` и `int proc_pid`. Благодаря потоковой генерации при чтении `open()` не аллоцирует буферы памяти, а `fileclose()` не требует отдельного обработчика `procfs_close()`.

Перехват операций в слое VFS выполнен в `kernel/sysfile.c` и `kernel/file.c`:
- функция `procfs_strip_prefix()` (`kernel/procfs.c`) нормализует пути `/proc`, `//proc/...`, а также относительные пути `./proc` и `proc/...`, но только если текущий рабочий каталог процесса `myproc()->cwd` является корнем (`ROOTDEV`, `ROOTINO`), чтобы не перехватывать одноимённые файлы в подкаталогах;
- в `sys_open()` при `procfs_is_path(path)` транзакция журнала `begin_op()`/`end_op()` не открывается — сразу выделяются слот `filealloc()` и дескриптор `fdalloc()`, после чего вызывается `procfs_open()`;
- системные вызовы `sys_link()`, `sys_unlink()`, `sys_mkdir()`, `sys_mknod()` и `sys_chdir()` для путей `/proc` немедленно возвращают `-1`;
- в `fileread()`, `filewrite()` и `filestat()` добавлена маршрутизация на `procfs_read()`, `procfs_write()` и `procfs_stat()`, а при чтении корневого каталога (`ROOTDEV`, `ROOTINO`) в конце реальных записей (`r == 0 && f->off == root_sz`) ядро один раз подмешивает виртуальную запись `dirent` с именем `"proc"` и `inum = PROC_INO_BASE`, сдвигая `f->off` на `sizeof(struct dirent)`.

Нумерация `inode` реализована компактной формулой в `node_inum(enum proc_node_type node, int slot)` (`PROCFS_PID_SLOT_STRIDE = 16`):
```c
static ushort
node_inum(enum proc_node_type node, int slot)
{
  if (node == PROC_ROOT)
    return PROC_INO_BASE;
  if (slot >= 0 && slot < NPROC)
    return (ushort)(PROC_INO_BASE + (slot + 1) * PROCFS_PID_SLOT_STRIDE + node);
  return (ushort)(PROC_INO_BASE + node);
}
```
Так как значения `enum proc_node_type` лежат в диапазоне `1..10 < 16`, глобальные файлы (`slot == -1`) и узлы каждого слота `proc[0..NPROC-1]` получают гарантированно непересекающиеся `ushort inum`. При указании `/proc/self` в `resolve_proc_path()` подставляется `myproc()->pid`, поэтому `stat("/proc/self")` и `stat("/proc/<pid>")` возвращают идентичные метаданные.

== Потоковый вывод (`pstream`), `ps_printf` и валидация ввода (`parse_uint`)

Вместо выделения постраничного буфера снапшота на каждый `open()` реализован потоковый эмиттер `struct pstream` на стеке внутри `procfs_read()`: генератор узла формирует содержимое с нуля, а `ps_append()` вырезает только запрошенное окно `[f->off, f->off + n)` и копирует его в `ps->buf[128]`. При заполнении 128-байтного буфера `ps_flush()` сбрасывает данные в пространство пользователя через `either_copyout()`.

```c
struct pstream {
  uint64 dst;
  uint off;
  uint cap;
  uint pos;
  uint copied;
  char buf[128];
  uint blen;
  int err;
};
```

Использование 128-байтного стекового буфера важно для подсистемы свопинга: каждый вызов `either_copyout()` проходит через `walkaddr_pin()` и `swap_unpin_pa()` с захватом `coremap.lock`. Батчинг на порядок снижает число обращений к `coremap.lock`, не нагружая 4-килобайтный стек ядра. Кроме того, так как `either_copyout()` при подкачке может засыпать на дисковом I/O, *все спинлоки ядра (`proc[i].lock`, `tickslock`, `coremap.lock`, `wait_lock`) отпускаются строго до вызова `ps_printf()`*.

Для форматирования вывода в `kernel/procfs.c` реализован облегчённый `ps_printf()` (`<stdarg.h>`), поддерживающий `%s`, `%d`, `%u` (`uint64`), `%x` (`0x...`), `%p` (`0x` + 16 hex-цифр) и `%%`, передавая литеральные фрагменты форматной строки в `ps_append()` целиком. Для разбора чисел написана единая функция `parse_uint(s, len, strict, &out)`, которая обслуживает как строгий разбор PID в пути (`strict = 1`, диапазон `1..1000000`), так и пользовательский ввод при `write()` (`strict = 0`, допускаются пробелы и перевод строки).

== Глобальные узлы мониторинга (`meminfo`, `swapinfo`, `uptime`)

#figure(
  table(
    columns: (1.1fr, 0.7fr, 2.2fr),
    inset: 4.5pt,
    align: (left, center, left),
    table.header([*Узел*], [*Доступ*], [*Источник данных и выводимые метрики*]),
    [`/proc/meminfo`], [RO], [`PHYSPAGES`, `free_ram_pages()`, `SUPERPAGESAMOUNT`, `free_super_pages()` (`kernel/kalloc.c`): `MemTotal`, `MemFree`, `MemUsed` (4K) и `HugeTotal`, `HugeFree`, `HugeUsed` (2M).],
    [`/proc/swapinfo`], [RO], [`swap_get_stats()` (`kernel/swap.c`): `SwapTotal`/`Free`/`Used` (`slotmap`), `CoremapPages`, `Swappable`, `Pinned`, `ClockHand`, `SwapOutTotal`, `SwapInTotal`, `ClockPasses`.],
    [`/proc/uptime`], [RO], [Счётчик `ticks` под `tickslock`: время работы в секундах (с точностью до `0.1` с, т.к. таймер срабатывает с частотой 10 Гц) и число тиков.]
  ),
  caption: [Глобальные узлы мониторинга `/proc`]
) <tab-procfs-ro>

В `kernel/kalloc.c` добавлен O(1)-счётчик `kmem.free_super_pages` (обновляется в `kinit()`, `superfree()` и `superalloc()` под `kmem.lock`) и геттер `free_super_pages()`. В `kernel/swap.c` добавлены счётчики `swap_out_total`, `swap_in_total` и `clock_passes`; при сборе `struct swap_stats` в `swap_get_stats()` сначала вызывается `free_swap_pages()` (под `slotmap.lock`), а затем отдельно захватывается `coremap.lock` без вложенных блокировок.

== Узлы управления ядром (`shebang_depth`, `huge_enable`, `swap_enable`)

Три глобальных файла поддерживают как чтение, так и запись (`O_WRONLY` / `O_RDWR`, в том числе редирект шелла `echo ... > /proc/...` с флагами `O_WRONLY | O_CREATE | O_TRUNC`):
- `/proc/shebang_depth`: читает и изменяет `MAX_DEPTH` (`1..16`, по умолчанию `5`) через `get_shebang_depth()` и `set_shebang_depth()` в `kernel/exec.c`. Это позволило полностью удалить системный вызов `SYS_set_shebang_depth` (`23`) из `kernel/syscall.h`, `kernel/syscall.c`, `user/user.h`, `user/usys.pl` и утилиту `user/shebangdepth.c`.
- `/proc/huge_enable`: управляет флагом `int huge_enable = 1` в `kernel/vm.c`. При значении `0` аллокатор `uvmalloc()` и копирование `uvmcopy()` переходят на обычные 4 КБ страницы вместо 2 МБ суперстраниц.
- `/proc/swap_enable`: управляет флагом `int swap_enable = 1` в `kernel/kalloc.c`. При значении `0` функция `kalloc()` при нехватке RAM не вызывает `swap_out()`, возвращая `0` (уже вытесненные страницы продолжают подкачиваться через `swap_in()`).

== Инспекция процессов (`/proc/<pid>/status` и `/proc/<pid>/smaps`)

Для `/proc/<pid>/status` в `kernel/proc.c` реализована `proc_get_status(int pid, struct proc_status_info *out)`. Функция соблюдает строгий порядок блокировок `wait_lock -> p->lock` для безопасного чтения `p->parent->pid`, подсчитывает открытые дескрипторы в `p->ofile[0..NOFILE-1]`, копирует поля `Name`, `Pid`, `PPid`, `State`, `Killed`, `sz`, `open_fds`, `chan` и отпускает оба лока до форматирования в `build_pid_status()`.

Для `/proc/<pid>/smaps` в `kernel/proc.c` реализована `proc_collect_smaps(int pid, struct smap_region *regs, int max_regs, struct smap_summary *sum)`:
1. Под `p->lock` выполняется проход по виртуальным адресам `[0, PGROUNDUP(p->sz))` с вызовом `walk(pt, va, 0)` (без выделения новых таблиц страниц).
2. Каждая запись классифицируется на 4 состояния:
   - `LAZY` (`pte == 0` или не выставлены `PTE_V | PTE_SWAP`) — зарезервированная, но ещё не тронутая память (`sbrklazy`), шаг `PGSIZE`;
   - `2M RAM` (`PTE_V && PTE_SUPER`) — 2 МБ суперстраница, шаг `SUPERPGSIZE - (va % SUPERPGSIZE)`;
   - `4K RAM` / `4K GUARD` (`PTE_V`) — обычная резидентная страница (`RAM` при `PTE_U`, `GUARD` при сброшенном `PTE_U` на сторожевой странице стека);
   - `4K SWAP` (`PTE_SWAP`) — страница, вытесненная на диск `swap.img`.
3. Смежные регионы с совпадающими `(is_super, state, perms)` объединяются в одну строку таблицы. Чтобы не занимать 4 КБ стек ядра массивом `regs[]`, `build_pid_smaps()` временно выделяет 1 страницу через `kalloc()` (до `170` склеенных регионов) и освобождает её через `kfree()` сразу после вывода. В конце выводится итоговая сводка `Summary: Total=...K RSS=...K Huge=...K Swapped=...K Lazy=...K`.

== Тестирование и верификация

В `user/proctest.c` реализовано 7 автоматических проверок (подключены в `Makefile` и `runtests`):
1. `ls_and_stat` — проверка виртуальной записи `"proc"` в `/`, `stat("/proc")`, `stat("//proc")`, `stat("./proc")`, листинга `/proc` и `/proc/self`, равенства `ino` у `/proc/self` и `/proc/<pid>`, а также негативных сценариев (`open` несуществующих узлов, `O_CREATE`, запись в RO/DIR, `unlink`, `mkdir`, `chdir`).
2. `global_ro` — проверка формата `/proc/meminfo`, `/proc/swapinfo` и `/proc/uptime` (до и после `pause(2)`).
3. `shebang_depth_rw` — чтение, запись `"10\n"` с `O_WRONLY | O_CREATE | O_TRUNC`, отказ на `"0\n"`, `"17\n"`, `"abc\n"` и восстановление `"5\n"`.
4. `toggles_rw` — проверка `/proc/huge_enable` и `/proc/swap_enable`, включая реальное отключение/включение выделения 2 МБ суперстраниц в дочернем процессе через `sbrk(SUPERPGSIZE)` и `pgpte()`.
5. `status` — проверка `Name:   proctest`, `State:  RUNNING` и `OpenFD:` в `/proc/self/status`.
6. `smaps` — выделение 4 КБ страниц, одной 2 МБ суперстраницы и 4 `sbrklazy`-страниц, чтение `/proc/self/smaps` порциями по 17 байт для проверки потокового среза `pstream` и проверка наличия `4K`, `2M`, `GUARD`, `RAM`, `LAZY`, `Summary:`.
7. `leak_check` — сравнение `swap_stats(0) + swap_stats(1)` до и после всех тестов.

После финальных правок в Docker + QEMU (`-m 128M -smp 3`) все 4 набора `runtests` (`shebangtest`, `hugepagetest`, `swaptest`, `proctest`) завершились с `ALL PASSED`, а `usertests -q` — с `ALL TESTS PASSED`.

#doc
]
}
