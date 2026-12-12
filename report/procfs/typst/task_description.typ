#let description(
  doc
) = {
  [
= Цель

Реализовать в ядре учебной операционной системы Xv6 (архитектура RISC-V Sv39, многопроцессорная конфигурация `-smp 3`) виртуальную файловую систему `/proc` без дискового хранения, обеспечивающую стандартный файловый интерфейс (`open`, `read`, `write`, `stat`, `ls`, `cat`, `echo >`) для мониторинга памяти, подсистемы подкачки, аптайма и состояния процессов, а также для динамического управления параметрами ядра и замены отладочного системного вызова `set_shebang_depth`.

= Задачи

1. Выделить виртуальное устройство `PROCDEV = 2` и диапазон номеров `inode` (`PROC_INO_BASE = 0x8000`) в `kernel/param.h` с защитной проверкой в `fsinit()` (`kernel/fs.c`), добавить тип дескриптора `FD_PROC` в `kernel/file.h` и перехват операций `/proc` и `./proc` в `kernel/sysfile.c` и `kernel/file.c` (включая инъекцию записи `"proc"` при чтении корневого каталога и запрет мутирующих операций).
2. Реализовать в `kernel/procfs.h` и `kernel/procfs.c` табличный роутинг глобальных и процессных узлов, алиас `/proc/self`, единый парсер целых чисел `parse_uint()`, арифметическую схему `node_inum()` и потоковый эмиттер со стека (`struct pstream` + `ps_printf()`) без аллокации страничных буферов при `open()` и без удержания спинлоков при `either_copyout()`.
3. Добавить глобальные узлы мониторинга: `/proc/meminfo` (счётчик `free_super_pages()` в `kernel/kalloc.c` для 2 МБ суперстраниц наряду с 4 КБ RAM), `/proc/swapinfo` (`struct swap_stats` и счётчики `swap_out_total`, `swap_in_total`, `clock_passes` в `kernel/swap.h` и `kernel/swap.c`) и `/proc/uptime` (чтение `ticks` под `tickslock`).
4. Добавить глобальные управляющие узлы с поддержкой записи: `/proc/shebang_depth` (`1..16` в `kernel/exec.c`), `/proc/huge_enable` (`kernel/vm.c`) и `/proc/swap_enable` (`kernel/kalloc.c`), удалив устаревший системный вызов `SYS_set_shebang_depth` и утилиту `user/shebangdepth.c`.
5. Реализовать инспекцию процессов в `kernel/proc.c` и `kernel/procfs.c`: `/proc/<pid>/status` (`proc_get_status()` с порядком блокировок `wait_lock -> p->lock`) и `/proc/<pid>/smaps` (`proc_collect_smaps()` с классификацией `4K`/`2M`, `RAM`/`SWAP`/`LAZY`/`GUARD`, правами `RWXU`, склейкой соседних регионов и строкой `Summary`).
6. Разработать набор тестов `user/proctest.c`, интегрировать его в `Makefile` и `runtests`, и подтвердить успешное прохождение `shebangtest`, `hugepagetest`, `swaptest`, `proctest` и `usertests -q`.

#doc
]
}
